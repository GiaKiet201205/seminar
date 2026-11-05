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
