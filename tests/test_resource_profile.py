"""Check profile validation and real Linux allocation/CPU limits in a child."""
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from scripts.resource_profile import profile_arguments, low_memory_arguments


class ResourceProfileTest(unittest.TestCase):
    def test_low_memory(self):
        args = low_memory_arguments(['data.tcsr'])
        self.assertEqual(args[args.index('--threads') + 1], '1')
        self.assertIn('mmap', args)
        self.assertIn('scan', args)
        for args in (['--threads','4'], ['--incoming-mode','memory'], ['--workspace-mb','65'],
                     ['--heap-limit-mb','0'], ['--candidate-mode','eager']):
            with self.assertRaises(ValueError):
                low_memory_arguments(args)
    def test_configuration(self):
        self.assertEqual(profile_arguments(['data.tcsr'])[-4:],
                         ['--candidate-mode', 'lazy', '--threads', '4'])
        self.assertEqual(profile_arguments(['data.tcsr', '--threads=1'])[-1], '1')
        for args in (['--threads', '8'], ['--threads=0'], ['--candidate-mode=eager']):
            with self.assertRaises(ValueError):
                profile_arguments(args)

    def test_kernel_limits(self):
        subprocess.run([sys.executable, '-c', '''
import os, resource
from pathlib import Path
from scripts.resource_profile import restrict_cpus, restrict_memory, MEMORY_BYTES
before = os.sched_getaffinity(0)
cpus = restrict_cpus()
assert set(cpus) <= before and 1 <= len(cpus) <= 4
cores = set()
for cpu in cpus:
    p = Path(f'/sys/devices/system/cpu/cpu{cpu}/topology')
    cores.add(((p/'physical_package_id').read_text(), (p/'core_id').read_text()))
assert len(cores) == len(cpus)
budget = restrict_memory()
assert resource.getrlimit(resource.RLIMIT_AS)[0] == budget <= MEMORY_BYTES
try:
    bytearray(MEMORY_BYTES + 1024**3)
except MemoryError:
    pass
else:
    raise AssertionError('Allocation exceeded profile limit')
'''], cwd=ROOT, check=True)


if __name__ == '__main__':
    unittest.main()
