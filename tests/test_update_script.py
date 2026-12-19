"""Run the actual flash script against fake firmware/serial tools; no hardware access."""
from pathlib import Path
import json,os,subprocess,tempfile,unittest

ROOT=Path(__file__).resolve().parents[1]

class UpdateScriptTest(unittest.TestCase):
    def test_ota_offsets_and_confirmation(self):
        with tempfile.TemporaryDirectory(prefix='ultra-update-') as temporary:
            folder=Path(temporary)
            firmware=folder/'test-O.bin'
            image=bytearray(256);image[0]=0xe9;image[12:14]=bytes.fromhex('1200');image[32:36]=bytes.fromhex('3254cdab');firmware.write_bytes(image)
            data=folder/'data';parser=data/'packages/esp32/hardware/esp32/3.3.12/tools/gen_esp32part.py';parser.parent.mkdir(parents=True)
            parser.write_text('print("otadata,data,ota,0xe000,0x2000,\\napp0,app,ota_0,0x10000,0x300000,\\napp1,app,ota_1,0x310000,0x300000,")\n')
            log=folder/'commands.jsonl';esp=folder/'esptool'
            esp.write_text('''#!/usr/bin/env python3
import json,os,sys
from pathlib import Path
args=sys.argv[1:]
with open(os.environ['TEST_ESP_LOG'],'a') as out:out.write(json.dumps(args)+'\\n')
if 'read-flash' in args:
    Path(args[-1]).write_bytes(bytes([255])*8192)
elif 'write-flash' not in args:
    sys.exit('unexpected command')
''');esp.chmod(0o755)
            env=dict(os.environ,ESPTOOL=str(esp),ARDUINO_DIRECTORIES_DATA=str(data),TEST_ESP_LOG=str(log))
            for slot,offset in [('auto','0x10000'),('app0','0x10000'),('app1','0x310000')]:
                command=['bash',str(ROOT/'bin/update.sh'),'--port','FAKE_ONLY']
                if slot!='auto':command+=['--ota',slot]
                command+=[str(firmware)]
                log.write_text('')
                result=subprocess.run(command,input='n\n',env=env,text=True,capture_output=True)
                self.assertNotEqual(result.returncode,0)
                self.assertIn('('+offset+')',result.stdout,result.stderr)
                self.assertNotIn('command not found',result.stderr)
                commands=[json.loads(line) for line in log.read_text().splitlines()]
                self.assertTrue(commands)
                self.assertFalse(any('write-flash' in args for args in commands),'Declining must never write')
                log.write_text('')
                result=subprocess.run(command,input='y\n',env=env,text=True,capture_output=True)
                self.assertEqual(result.returncode,0,result.stderr)
                writes=[json.loads(line) for line in log.read_text().splitlines() if 'write-flash' in line]
                self.assertEqual(len(writes),1)
                self.assertEqual(writes[0][-2:],[offset,str(firmware)])

if __name__=='__main__':unittest.main()
