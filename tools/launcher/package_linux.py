"""Assemble the portable linux-x64 package: launcher, controller bridge, co-op server and sealed build kits."""
import hashlib,json,os,re,shutil,subprocess,sys,tarfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/local_build'))
from compile_game import digest
from export_linux import LINK,extract
from generate_game import GAMES
from linux_server import freeze
from linux_sources import fetch
KITS={'file1':'build-kit','file2':'build-kit-file2'}
SDL={'name':'SDL2-2.32.10.tar.gz','sha256':'5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165',
     'url':'https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz'}
# %k is this file's own path, so the entry works from any extracted folder.
ENTRY='''[Desktop Entry]
Type=Application
Name=RE: Outbreak
Exec=sh -c "exec \\\\"\\\\$(dirname \\\\"\\\\$1\\\\")/Outbreak.Launcher\\\\"" outbreak %k
Icon=applications-games
Categories=Game;
Terminal=false
'''
def run(*args,**kw):
    print('+',' '.join(map(str,args)),flush=True)
    subprocess.run([str(a) for a in args],check=True,**kw)
def controller_bridge(archives,work,output,licences):
    """Build the SDL bridge with the kit's compiler and sysroot, with SDL inside it."""
    clang,sysroot=extract(archives,'clang'),extract(archives,'sysroot')
    source=work/SDL['name'].removesuffix('.tar.gz')
    if not source.exists():
        with tarfile.open(fetch(archives,SDL['name'],SDL)) as stream:stream.extractall(work,filter='data')
    build=work/'sdl-build'
    run('cmake','-S',source,'-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',f'-DCMAKE_SYSROOT={sysroot}',
        f'-DCMAKE_C_COMPILER={clang/"bin/clang"}',f'-DCMAKE_AR={clang/"bin/llvm-ar"}',f'-DCMAKE_RANLIB={clang/"bin/llvm-ranlib"}',
        '-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -rtlib=compiler-rt',
        *[f'-DCMAKE_FIND_ROOT_PATH_MODE_{kind}=ONLY' for kind in ('LIBRARY','INCLUDE','PACKAGE')],
        '-DSDL_SHARED=OFF','-DSDL_STATIC=ON','-DSDL_STATIC_PIC=ON','-DSDL_TEST=OFF',
        *[f'-DSDL_{part}=OFF' for part in ('AUDIO','VIDEO','RENDER','HAPTIC','SENSOR','DBUS','IBUS')],
        env={**os.environ,'PKG_CONFIG_LIBDIR':str(sysroot/'usr/lib/x86_64-linux-gnu/pkgconfig'),'PKG_CONFIG_SYSROOT_DIR':str(sysroot)})
    run('cmake','--build',build,'--target','SDL2-static')
    run(clang/'bin/clang++',f'--sysroot={sysroot}','-std=c++17','-O2','-shared','-fPIC',*[f'-I{build/path}' for path in ('include','include/SDL2','include-config-release/SDL2')],
        ROOT/'launcher/desktop/Platform/controllers_sdl.cpp',build/'libSDL2.a',*LINK,'-Wl,--exclude-libs,ALL','-Wl,--no-undefined','-lm','-ldl','-lpthread','-o',output)
    shutil.copy2(source/'LICENSE.txt',licences/'SDL2-LICENSE.txt')
def copy_kit(kit,game,target,seen):
    """Copy exactly the sealed inventory; hard-link files an earlier kit already placed."""
    record=json.loads((kit/'build-kit.json').read_text(encoding='utf-8'))
    if record.get('architecture')!='linux-x64' or record.get('elfSha256')!=GAMES[game]['sha256']:
        raise SystemExit(f'{kit} is not a sealed linux-x64 kit for {game}.')
    for entry in record['files']:
        source,destination=kit/entry['path'],target/entry['path']
        if digest(source)!=entry['sha256']:raise SystemExit('Build-kit input differs from its seal: '+str(source))
        destination.parent.mkdir(parents=True,exist_ok=True)
        key=entry['sha256'],os.access(source,os.X_OK)
        if key in seen:os.link(seen[key],destination)
        else:shutil.copy2(source,destination);seen[key]=destination
    shutil.copy2(kit/'build-kit.json',target)
    return digest(target/'build-kit.json')
def launcher_licences(stage,licences):
    """Copy the licence of every NuGet package the publish output contains."""
    packages=Path(os.environ.get('NUGET_PACKAGES',Path.home()/'.nuget/packages'))
    libraries=json.loads((stage/'Outbreak.Launcher.deps.json').read_text(encoding='utf-8'))['libraries']
    summary=[]
    for name,library in libraries.items():
        if library['type']=='project':continue
        folder=packages/name.removeprefix('runtimepack.').lower()
        specification=next(folder.glob('*.nuspec')).read_text(encoding='utf-8-sig')
        def value(tag):
            match=re.search(rf'<{tag}\b[^>]*>([^<]*)</{tag}>',specification)
            return match[1] if match else ''
        repository=re.search(r'<repository\b[^>]*\burl="([^"]+)"[^>]*?(?:\bcommit="([^"]+)")?\s*/>',specification)
        summary.append(f'{name}: {value("license")}. {value("copyright")}. {" ".join(filter(None,repository.groups())) if repository else value("projectUrl")}')
        for text in folder.iterdir():
            if re.match('(license|third-party-notices)',text.name,re.I):shutil.copy2(text,licences/f'{name.replace("/","-")}-{text.name}')
    mit=(ROOT/'LICENSES/ELFIO-MIT.txt').read_text(encoding='utf-8')
    (licences/'NuGet-packages.txt').write_text('\n'.join(summary)+'\n\nThe MIT License\n\n'+mit[mit.index('Permission is hereby granted'):],encoding='utf-8')
def package(stage,kits,archives,server,output):
    dirty=subprocess.check_output(['git','status','--porcelain','--untracked-files=normal','--ignore-submodules=dirty','--',':!launcher/desktop/packages.lock.json'],cwd=ROOT,text=True)
    if dirty:raise SystemExit('Commit the project sources before creating the corresponding-source archive.')
    version=re.search('<Version>([^<]+)</Version>',(ROOT/'launcher/desktop/Reo.Launcher.Desktop.csproj').read_text(encoding='utf-8'))[1]
    app=output/f'RE-Outbreak-{version}-Linux-x64';archive=output/(app.name+'.tar.xz')
    if app.exists() or archive.exists():raise SystemExit(f'Remove the previous package first: {app}')
    output.mkdir(parents=True,exist_ok=True)
    shutil.copytree(stage,app)
    licences=app/'LICENSES';shutil.copytree(ROOT/'LICENSES',licences)
    launcher_licences(stage,licences)
    work=output/'work';work.mkdir(exist_ok=True)
    controller_bridge(archives,work,app/'libReo.Platform.so',licences)
    seen={};identities={game:copy_kit(kits/game,game,app/folder,seen) for game,folder in KITS.items()}
    freeze(server,archives,kits/'file1',work,app/'tools/Reo.Services',licences/'server')
    (app/'platform-services.json').write_text(json.dumps({'server':{'executable':'tools/Reo.Services/Reo.Services',
        'source':'tools/Reo.Services/_internal/server'}},indent=2)+'\n',encoding='utf-8')
    (app/'sources').mkdir()
    run('git','-C',ROOT,'archive','HEAD','--format=tar','-o',app/'sources/project-source.tar')
    revision=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    (app/'distribution.json').write_text(json.dumps({'format':2,'installMode':'local-build','version':version,'platform':'linux-x64',
        'source':'https://github.com/Ninjacornix/reo','revision':revision,'prerelease':True,'bundledServer':True,
        'kitSha256':identities['file1'],'file2KitSha256':identities['file2']},indent=2)+'\n',encoding='utf-8')
    entry=app/'RE-Outbreak.desktop';entry.write_text(ENTRY,encoding='utf-8');entry.chmod(0o755)
    pending=archive.with_name(archive.name+'.new')
    with tarfile.open(pending,'w:xz') as stream:
        stream.add(app,app.name,filter=lambda item:item.replace(uid=0,gid=0,uname='',gname='',deep=False))
    pending.rename(archive)
    print(f'{digest(archive)}  {archive}')
