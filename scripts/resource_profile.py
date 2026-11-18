"""Linux resource settings for the 8 GB / four physical core run profile."""
import argparse
import os
from pathlib import Path
import resource


MEMORY_BYTES = 6 * 1024 ** 3


def profile_arguments(arguments):
    parser = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
    parser.add_argument('--threads', default='auto')
    parser.add_argument('--candidate-mode', default='lazy')
    options, _ = parser.parse_known_args(arguments)
    if options.candidate_mode != 'lazy':
        raise ValueError('8gb-4core requires --candidate-mode lazy')
    if options.threads != 'auto' and not 1 <= int(options.threads) <= 4:
        raise ValueError('8gb-4core requires --threads between 1 and 4 (or auto)')
    return [*arguments, '--candidate-mode', 'lazy', '--threads',
            '4' if options.threads == 'auto' else options.threads]


def low_memory_arguments(arguments):
    parser = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
    parser.add_argument('--threads', default='1')
    parser.add_argument('--candidate-mode', default='lazy')
    parser.add_argument('--graph-storage', default='mmap')
    parser.add_argument('--incoming-mode', default='scan')
    parser.add_argument('--workspace-mb', type=int, default=16)
    parser.add_argument('--heap-limit-mb', type=int, default=512)
    parser.add_argument('--result-buffer-rows', type=int, default=128)
    options, _ = parser.parse_known_args(arguments)
    if options.threads not in ('1', 'auto') or options.candidate_mode != 'lazy':
        raise ValueError('low-memory requires lazy mode and one worker')
    if options.graph_storage not in ('auto', 'mmap') or options.incoming_mode != 'scan':
        raise ValueError('low-memory requires mapped CSR and incoming scan')
    if not 0 <= options.workspace_mb <= 64 or options.heap_limit_mb < 1 or options.result_buffer_rows < 1:
        raise ValueError('low-memory requires workspace 0..64 MiB, positive heap limit and result buffer')
    return [*arguments, '--candidate-mode', 'lazy', '--threads', '1', '--graph-storage', 'mmap',
            '--incoming-mode', 'scan', '--workspace-mb', str(options.workspace_mb),
            '--heap-limit-mb', str(options.heap_limit_mb), '--result-buffer-rows', str(options.result_buffer_rows)]


def restrict_cpus():
    # One logical CPU per physical core; respect the caller's existing affinity.
    selected = {}
    for cpu in sorted(os.sched_getaffinity(0)):
        topology = Path(f'/sys/devices/system/cpu/cpu{cpu}/topology')
        key = ((topology / 'physical_package_id').read_text().strip(),
               (topology / 'core_id').read_text().strip())
        selected.setdefault(key, cpu)
        if len(selected) == 4:
            break
    cpus = sorted(selected.values())
    os.sched_setaffinity(0, cpus)
    return cpus


def restrict_memory():
    # Address space, not RSS: fail allocation rather than consume all system RAM.
    soft, hard = resource.getrlimit(resource.RLIMIT_AS)
    limits = [MEMORY_BYTES, *[n for n in (soft, hard) if n != resource.RLIM_INFINITY]]
    budget = min(limits)
    resource.setrlimit(resource.RLIMIT_AS, (budget, hard))
    return budget
