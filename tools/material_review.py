"""Prepare the opt-in arena material study and launch either version without changing Assets.

python3 tools/material_review.py prepare
python3 tools/material_review.py run polished
python3 tools/material_review.py run original
"""
import argparse
import hashlib
import json
import shutil
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
REVIEW = ROOT / 'output/material-review'
RUNTIME = REVIEW / 'runtime'
TEXTURES = ROOT / 'output/material-textures/polished-2k'
SCENE = 'arena-02-polished'
BEFORE = 'arena-02-before-polish'


def applied_review():
    pointer=REVIEW/'latest-integration.txt'
    if not pointer.exists():return None
    directory=Path(pointer.read_text().strip())
    path=directory/'integration.json'
    if not path.exists():return None
    info=json.loads(path.read_text())
    return (directory,info) if info.get('status')=='applied' else None


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def seal(image, axis, band=80):
    """Symmetric low-frequency edge correction; endpoints match without adding a border."""
    a = np.moveaxis(image, axis, 0).copy()
    for d in range(band):
        t = d / band
        weight = 1 - t*t*(3-2*t)
        left, right = a[d].copy(), a[-1-d].copy()
        mean = (left+right)*0.5
        a[d] = left+(mean-left)*weight
        a[-1-d] = right+(mean-right)*weight
    return np.moveaxis(a, 0, axis)


def finish(source, repeat_v=True):
    with Image.open(source) as im:
        native = im.size
        im = im.convert('RGB').resize((2048, 2048), Image.Resampling.LANCZOS)
        im = im.filter(ImageFilter.UnsharpMask(radius=1.1, percent=35, threshold=2))
    a = np.asarray(im, dtype=np.float32)
    a = seal(a, 1)
    if repeat_v:
        a = seal(a, 0)
    a = np.clip(np.rint(a), 0, 255).astype(np.uint8)
    assert np.array_equal(a[:, 0], a[:, -1])
    if repeat_v:
        assert np.array_equal(a[0], a[-1])
    return a, native


def setup_runtime():
    game = RUNTIME/'Assets/Game'
    scenes = game/'Scenes'
    scenes.mkdir(parents=True, exist_ok=True)
    for source, target in [(ROOT/'Assets/Engine', RUNTIME/'Assets/Engine'),
                           (ROOT/'Assets/Game/Shared', game/'Shared'),
                           (ROOT/'tools', RUNTIME/'tools'), (ROOT/'.venv', RUNTIME/'.venv')]:
        if not target.exists():
            target.symlink_to(source, target_is_directory=True)
    for source in (ROOT/'Assets/Game/Scenes').iterdir():
        if source.is_dir() and not (scenes/source.name).exists():
            (scenes/source.name).symlink_to(source, target_is_directory=True)
    target = scenes/SCENE
    (target/'Scripts').mkdir(parents=True, exist_ok=True)
    shutil.copytree(ROOT/'Assets/Game/Scenes/arena-02/Scripts', target/'Scripts', dirs_exist_ok=True)
    project = game/'Project.json'
    if not project.exists():
        shutil.copy2(ROOT/'Assets/Game/Project.json', project)
    applied=applied_review()
    if applied:
        directory,info=applied
        source=ROOT/info['backup']/'arena-02'
        baseline=scenes/BEFORE
        baseline.mkdir(exist_ok=True)
        # Real catalog/scene paths keep relative engine/shared catalog imports
        # correct. Large model, texture and material directories remain shared.
        shutil.copy2(source/'Catalog.json',baseline/'Catalog.json')
        scene=json.loads((source/'arena-02.scene.json').read_text())
        scene['id']=BEFORE
        (baseline/(BEFORE+'.scene.json')).write_text(json.dumps(scene,indent=2)+'\n')
        for name in ('Models','Textures','Materials','Scripts'):
            link=baseline/name
            if link.is_symlink() and link.resolve()!=(source/name).resolve():link.unlink()
            if not link.exists():link.symlink_to(source/name,target_is_directory=True)
        data=json.loads(project.read_text())
        if not any(s['id']==BEFORE for s in data['scenes']):
            data['scenes'].append({'id':BEFORE,'source':f'Scenes/{BEFORE}/{BEFORE}.scene.json'})
            project.write_text(json.dumps(data,indent=2)+'\n')
    return target


def ground():
    """Combine the new tile with the previous arena's broad variation/contact bake."""
    source = ROOT/'Assets/Game/Scenes/arena-02/Source/ground_color.png'
    with Image.open(source) as im:
        old = np.asarray(im.convert('RGB'), dtype=np.float32)/255
    with Image.open(TEXTURES/'sand_2k.png') as im:
        tile = np.asarray(im.convert('RGB'), dtype=np.float32)/255
    h,w = old.shape[:2]
    # The saved arena's continuous ground spans x=-32..32, y=-22..24 metres.
    xs = -32+(np.arange(w)+0.5)*64/w
    ys = 24-(np.arange(h)+0.5)*46/h
    u = np.mod((xs+0.5)*0.5,1)*2048
    v = np.mod(1-(ys+0.5)*0.5,1)*2048
    ix,iy = np.floor(u).astype(int)%2048,np.floor(v).astype(int)%2048
    sampled = tile[iy[:,None],ix[None,:]]
    base = np.array([246,170,122],dtype=np.float32)/255
    result = old*0.35+sampled*np.clip(old/base,0.5,1.3)*0.65
    Image.fromarray(np.uint8(np.clip(result,0,1)*255)).save(TEXTURES/'arena_ground_baked.png')


def prepare():
    TEXTURES.mkdir(parents=True, exist_ok=True)
    records=[]
    for key in ('clay_top','clay_side','sand','water_surface','wood'):
        source = ROOT/'output/material-textures'/f'{key}_native_draft.png'
        a,native = finish(source,repeat_v=key!='clay_side')
        target = TEXTURES/f'{key}_2k.png'
        Image.fromarray(a).save(target)
        records.append({'material':key,'source':str(source.relative_to(ROOT)),
                        'native_size':native,'export_size':[2048,2048],
                        'upscaled':native!=(2048,2048),'repeat_u':True,
                        'repeat_v':key!='clay_side','seam_u_max':0,
                        'seam_v_max':0 if key!='clay_side' else None})
    with Image.open(TEXTURES/'wood_2k.png') as im:
        a=np.asarray(im,dtype=np.float32)
    # Same pigment, softly lighter tops/edge faces. No black frame baked into a repeat tile.
    Image.fromarray(np.uint8(np.clip(a+(255-a)*0.12,0,255))).save(TEXTURES/'wood_light_2k.png')
    ground()
    setup_runtime()
    originals=[ROOT/'Assets/Game/Scenes/arena-02/arena-02.blend',
               ROOT/'Assets/Game/Scenes/arena-02/Models/arena.glb',
               ROOT/'tools/blender/kits/canyon_kit.py',
               ROOT/'tools/blender/kits/canyon_textures.py']
    originals += list((ROOT/'Assets/Game/Shared/Kits/canyon/Textures').glob('*.png'))
    manifest=REVIEW/'review.json'
    prior=json.loads(manifest.read_text()) if manifest.exists() else {}
    baseline=prior.get('original_hashes') or {str(p.relative_to(ROOT)):sha(p) for p in originals}
    manifest.write_text(json.dumps({'textures':records,'original_hashes':baseline,
        'notes':'Upscaled AI color maps; exact RGB endpoint continuity in declared repeat axes. Original assets/recipes are preserved. Study uses independent meshes/materials and an isolated runtime Project.json.'},indent=2)+'\n')
    print('Prepared seamless 2048x2048 maps and isolated runtime:',REVIEW)


def check():
    data=json.loads((REVIEW/'review.json').read_text())
    for record in data['textures']:
        with Image.open(TEXTURES/(record['material']+'_2k.png')) as im:
            a=np.asarray(im)
            assert im.size==(2048,2048)
        assert np.array_equal(a[:,0],a[:,-1]),record['material']
        if record['repeat_v']:
            assert np.array_equal(a[0],a[-1]),record['material']
    applied=applied_review()
    if applied:
        directory,info=applied
        for path,old in info['backup_hashes'].items():
            assert sha(ROOT/info['backup']/path)==old, f'Backup changed: {path}'
        print('PASS: 2K dimensions, repeated edges match exactly, pre-polish backup intact.')
    else:
        for path,old in data['original_hashes'].items():
            assert sha(ROOT/path)==old, f'Original changed since review started: {path}'
        print('PASS: 2K dimensions, repeated edges match exactly, original assets and recipes unchanged.')


def run(which):
    setup_runtime()
    project=RUNTIME/'Assets/Game/Project.json'
    data=json.loads(project.read_text())
    entry=(BEFORE if which=='original' else 'arena-02') if applied_review() else ('arena-02' if which=='original' else SCENE)
    if entry not in {s['id'] for s in data['scenes']}:
        raise SystemExit('Export the polished scene from Blender first.')
    data['entry']=entry
    project.write_text(json.dumps(data,indent=2)+'\n')
    print('Launching',entry,'with isolated project settings',flush=True)
    subprocess.run([str(ROOT/'build/Engine')],cwd=RUNTIME,check=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=('prepare','check','run'))
    parser.add_argument('version',choices=('original','polished'),nargs='?',default='polished')
    args=parser.parse_args()
    {'prepare':prepare,'check':check,'run':lambda:run(args.version)}[args.action]()
