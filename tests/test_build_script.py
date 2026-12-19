"""Check build entry arguments without invoking the toolchain."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest


class BuildScriptTest(unittest.TestCase):
    def test_packaging(self):
        root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as temporary:
            project = Path(temporary)
            (project / 'bin').mkdir()
            script = project / 'bin/build.sh'
            shutil.copyfile(root / 'bin/build.sh', script)
            sdk = project / 'sdk'
            sdk.mkdir()
            sketch = project / 'Tesla-P4CAN-Ultra'
            sketch.mkdir()
            mocks = project / 'mocks'
            mocks.mkdir()
            for name, body in {
                'date': 'echo 202612191234',
                'python3': 'if [[ $1 == -c ]]; then echo "$TEST_RADIO"; else echo "$TEST_SKETCH"; fi',
                'arduino-cli': '''
for arg in "$@"; do
    if [[ $arg == --show-properties=expanded ]]; then exit 0; fi
done
mkdir -p "$TEST_SKETCH/build"
printf ota > "$TEST_SKETCH/build/Tesla-P4CAN-Ultra.ino.bin"
if [[ ${TEST_MISSING:-} != 1 ]]; then
    printf full > "$TEST_SKETCH/build/Tesla-P4CAN-Ultra.ino.merged.bin"
fi
''',
            }.items():
                executable = mocks / name
                executable.write_text('#!/bin/bash\nset -eu\n' + body + '\n')
                executable.chmod(0o755)
            env = dict(os.environ, PATH=str(mocks) + os.pathsep + os.environ['PATH'],
                       TEST_SKETCH=str(sketch))
            for radio in ('c6', 'c5'):
                env['TEST_RADIO'] = radio
                command = ['bash', str(script), '--sdk', str(sdk)]
                result = subprocess.run(command, env=env, capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                prefix = f'Edition-P4{radio.upper()}-202612191234-REV3-32'
                for kind, content in [('O', 'ota'), ('F', 'full')]:
                    self.assertEqual((project / 'bin/product' / f'{prefix}-{kind}.bin').read_text(), content)
                result = subprocess.run(command, env=env, capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('已存在', result.stderr)
            self.assertEqual(len(list((project / 'bin/product').iterdir())), 4)
            for path in (sketch / 'build').iterdir():
                path.unlink()
            for path in (project / 'bin/product').iterdir():
                path.unlink()
            env['TEST_MISSING'] = '1'
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('缺失或为空', result.stderr)
            self.assertEqual(list((project / 'bin/product').iterdir()), [])

    def test_arguments(self):
        root = Path(__file__).resolve().parents[1]
        self.check_arguments(root / 'bin/build.sh')

    def check_arguments(self, script):
        for args, expected in [(['--help'], 0), (['--sdk'], 1),
                               (['--sdk', str(script)], 1), (['--unknown'], 1)]:
            with self.subTest(args=args):
                result = subprocess.run(['bash', str(script), *args],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, expected)
                self.assertTrue(result.stdout if expected == 0 else result.stderr)


if __name__ == '__main__':
    unittest.main()
