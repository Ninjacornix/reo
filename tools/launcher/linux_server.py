"""Freeze the co-op server for the linux-x64 package with the build kit's pinned Python."""
import os,re,shutil,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/local_build'))
from export_linux import extract
from export_server_source import export
REQUIREMENTS=Path(__file__).with_name('requirements-linux-server.txt')
# The game's sysroot is Debian bullseye; the server must not need a newer system than the game.
GLIBC=31
WHEELS=('manylinux_2_28_x86_64','manylinux2014_x86_64','manylinux_2_17_x86_64')
# Unused modules that would pull ncurses and libobjc from the packaging system.
UNUSED=('readline','_ios_support')
def run(*args,**kw):
    print('+',' '.join(map(str,args)),flush=True)
    subprocess.run([str(a) for a in args],check=True,**kw)
def check(folder):
    """Reject libraries taken from the packaging system."""
    libraries={path.name for path in (folder/'_internal').glob('lib*.so*')}
    foreign=[name for name in sorted(libraries) if not name.startswith('libpython3.') and name!='libgcc_s.so.1']
    if foreign:raise SystemExit('The frozen server contains system libraries: '+', '.join(foreign))
    for path in folder.rglob('*'):
        if not path.is_file():continue
        with path.open('rb') as stream:
            if stream.read(4)!=b'\x7fELF':continue
        newest=max((int(minor) for minor in re.findall(rb'GLIBC_2\.(\d+)',path.read_bytes())),default=0)
        if newest>GLIBC:raise SystemExit(f'{path} needs glibc 2.{newest}; the package supports 2.{GLIBC}.')
def licences(environment,source,kit,target):
    """Copy the licences of openSNAP, the frozen wheels and the Python they run on."""
    target.mkdir()
    shutil.copy2(source/'LICENSE',target/'openSNAP-LICENSE')
    for metadata in sorted(environment.glob('*.dist-info')):
        name=metadata.name.removesuffix('.dist-info')
        texts=[path for path in metadata.rglob('*') if path.is_file() and re.match('(licen[cs]e|copying|notice|authors)',path.name,re.I)]
        if not texts:raise SystemExit('No licence text in '+metadata.name)
        for text in texts:shutil.copy2(text,target/f'{name}-{text.name}')
    components=sorted((kit/'notices/components').glob('python*'))
    if not components:raise SystemExit(f'{kit} has no Python licences.')
    for component in components:shutil.copytree(component,target/component.name)
def freeze(checkout,archives,kit,work,target,notices):
    """Export the patched openSNAP source and freeze its worker into target."""
    if not (checkout/'.git').exists():
        raise SystemExit(f'Clone openSNAP to {checkout} first; see network/server/README.md.')
    work=work/'server'
    if work.exists():shutil.rmtree(work)
    export(None,work/'component',ROOT,checkout=checkout)
    source=work/'component/source'
    clean={key:value for key,value in os.environ.items() if not key.startswith(('PYTHON','PIP_'))}
    # Imports during the freeze would otherwise leave caches in the source that is packaged.
    clean['PYTHONDONTWRITEBYTECODE']='1'
    portable=extract(archives,'python')/'bin/python3'
    run(portable,'-m','venv','--without-pip',work/'env',env=clean)
    python=work/'env/bin/python';packages=next((work/'env/lib').glob('python3.*/site-packages'))
    run(portable,'-m','pip','install','--no-deps','--require-hashes','--only-binary',':all:',*[f'--platform={name}' for name in WHEELS],
        '--target',packages,'--requirement',REQUIREMENTS,env=clean)
    command=[python,'-m','PyInstaller','--noconfirm','--clean','--onedir','--name','Reo.Services','--distpath',work/'dist',
             '--workpath',work/'build','--specpath',work,'--paths',source,'--collect-all','cryptography']
    for module in ('opensnap','opensnap_app','opensnap_web','opensnap_dns'):command+=['--collect-submodules',module]
    for module in UNUSED:command+=['--exclude-module',module]
    run(*command,'--add-data',f'{source}:server',ROOT/'network/server/worker.py',env={**clean,'PYTHONPATH':str(source)})
    frozen=work/'dist/Reo.Services'
    # PyInstaller takes libgcc from the packaging system; the kit's Clang archive has a portable one.
    shutil.copy2(extract(archives,'clang')/'libexec/libgcc_s.so.1',frozen/'_internal/libgcc_s.so.1')
    check(frozen)
    shutil.copytree(frozen,target,symlinks=True)
    licences(packages,source,kit,notices)
