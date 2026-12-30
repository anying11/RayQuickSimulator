"""Build a temporary MyDevice probe without writing to RayQuick's build tree."""
import json, pathlib, shlex, subprocess, sys
build = pathlib.Path(sys.argv[1]).resolve()
tests = pathlib.Path(__file__).resolve().parent
work = pathlib.Path.cwd()
entry = next(e for e in json.loads((build/'compile_commands.json').read_text()) if e['file'].endswith('/mydevice.cpp'))
cmd = shlex.split(entry['command'])
cmd = cmd[:cmd.index('-o')] + ['-I'+str(pathlib.Path(entry['file']).parent),'-c',str(tests/'rayquick_probe.cpp'),'-o',str(work/'probe.o')]
subprocess.run(cmd,cwd=build,check=True)
line = next(l for l in subprocess.check_output(['ninja','-t','commands','appProjector3D'],cwd=build,text=True).splitlines() if ' -o Project3D-' in l)
cmd = shlex.split(line.split(' && ')[1])
cmd[cmd.index('-o')+1]=str(work/'probe')
cmd[next(i for i,t in enumerate(cmd) if t.endswith('.dir/main.cpp.o'))]=str(work/'probe.o')
subprocess.run(cmd,cwd=build,check=True)
