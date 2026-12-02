"""Canyon material polish. The default entry point creates an isolated study.

import runpy
r = runpy.run_path('.../tools/blender/arenas/material_review.py')
r['apply'](); r['capture']('after'); r['export']()

apply(target_scene=..., maps_directory=...) updates only canyon environment
objects in the supplied scene, leaving characters and gameplay metadata intact.
"""
import json
import math
from pathlib import Path

import bpy
import bmesh
from mathutils import Vector
from mathutils.bvhtree import BVHTree

ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'output/material-review'
MAPS=ROOT/'output/material-textures/polished-2k'
PROJECT=OUT/'runtime'
SCENE_ID='arena-02-polished'
NAME='Arena02_MaterialReview'


def scene():
    existing=bpy.data.scenes.get(NAME)
    if existing:return existing
    with bpy.data.libraries.load(str(ROOT/'Assets/Game/Scenes/arena-02/arena-02.blend'),link=False) as (source,target):
        target.scenes=[source.scenes[0]]
    s=target.scenes[0];s.name=NAME;s['haki_material_review']=True
    return s


def role(material):
    if not material:return ''
    name=material.name.split('.')[0]
    return name.removeprefix('canyon_')


def bsdf(material):
    return next(n for n in material.node_tree.nodes if n.type=='BSDF_PRINCIPLED')


def linear(rgb):
    return tuple(c/12.92 if c<=0.04045 else ((c+0.055)/1.055)**2.4 for c in rgb)


def image(name):
    p=MAPS/name
    if not p.is_file():raise RuntimeError(f'Prepare textures first: {p}')
    im=bpy.data.images.load(str(p),check_existing=True)
    im.colorspace_settings.name='sRGB'
    return im


def replace_color(mat,filename):
    nodes,links=mat.node_tree.nodes,mat.node_tree.links
    shader=bsdf(mat)
    for link in list(shader.inputs['Base Color'].links):links.remove(link)
    tex=nodes.new('ShaderNodeTexImage');tex.image=image(filename)
    tex.interpolation='Linear';tex.extension='REPEAT'
    links.new(tex.outputs['Color'],shader.inputs['Base Color'])
    for link in list(shader.inputs['Normal'].links):links.remove(link)
    return tex


def tint(mat,rgb):
    shader=bsdf(mat)
    for link in list(shader.inputs['Base Color'].links):mat.node_tree.links.remove(link)
    shader.inputs['Base Color'].default_value=(*linear(rgb),1)


def vertex_tint(mat):
    shader=bsdf(mat);nodes,links=mat.node_tree.nodes,mat.node_tree.links
    old=list(shader.inputs['Base Color'].links)
    color=nodes.new('ShaderNodeVertexColor');color.layer_name='MaterialReview'
    mix=nodes.new('ShaderNodeMixRGB');mix.blend_type='MULTIPLY';mix.inputs[0].default_value=1
    if old:
        output=old[0].from_socket
        links.remove(old[0]);links.new(output,mix.inputs[1])
    else:mix.inputs[1].default_value=shader.inputs['Base Color'].default_value
    links.new(color.outputs['Color'],mix.inputs[2]);links.new(mix.outputs[0],shader.inputs['Base Color'])


def open_barrel_rim(mesh):
    """Remove the lathe's disk caps, which cover the separate recessed boards."""
    if 'barrel' not in mesh.name:return 0
    bm=bmesh.new();bm.from_mesh(mesh)
    top=max(v.co.z for v in bm.verts)
    faces=[f for f in bm.faces if abs(f.normal.z)>.99 and
           any(abs(f.calc_center_median().z-(top-offset))<.0005 for offset in (.014,.052))]
    count=len(faces)
    bmesh.ops.delete(bm,geom=faces,context='FACES')
    bm.to_mesh(mesh);bm.free();mesh.update()
    return count


def bake_ground(maps_directory, bounds):
    """Rebuild the unique ground color after an arena layout rebuild."""
    import numpy as np
    directory=Path(maps_directory)
    raw=bpy.data.images.load(str(directory/'ground_color.png'),check_existing=False)
    tile=bpy.data.images.load(str(directory/'sand_2k.png'),check_existing=False)
    w,h=raw.size;tw,th=tile.size
    old=np.empty(w*h*4,dtype=np.float32);raw.pixels.foreach_get(old)
    old=old.reshape(h,w,4)[...,:3]
    pixels=np.empty(tw*th*4,dtype=np.float32);tile.pixels.foreach_get(pixels)
    pixels=pixels.reshape(th,tw,4)[...,:3]
    x0,y0,x1,y1=bounds
    xs=x0+(np.arange(w)+.5)*(x1-x0)/w
    ys=y0+(np.arange(h)+.5)*(y1-y0)/h
    ix=(np.floor(np.mod((xs+.5)*.5,1)*tw).astype(int))%tw
    iy=(np.floor(np.mod((ys+.5)*.5,1)*th).astype(int))%th
    sample=pixels[iy[:,None],ix[None,:]]
    pigment=json.loads((ROOT/'docs/palette.json').read_text())['environment']['floor_sand']['base'].lstrip('#')
    base=np.array([int(pigment[i:i+2],16)/255 for i in (0,2,4)])
    result=np.clip(old*.35+sample*np.clip(old/base,.5,1.3)*.65,0,1)
    image=bpy.data.images.new('arena_ground_polished',w,h,alpha=False)
    rgba=np.concatenate((result,np.ones((h,w,1))),axis=2).astype(np.float32)
    image.pixels.foreach_set(rgba.ravel());image.update()
    image.filepath_raw=str(directory/'arena_ground_baked.png');image.file_format='PNG';image.save()
    for im in (raw,tile,image):bpy.data.images.remove(im)


def apply(target_scene=None, maps_directory=None):
    global MAPS
    s=target_scene if target_scene is not None else scene()
    if maps_directory is not None:MAPS=Path(maps_directory)
    if s.get('material_review_applied'):
        print('Canyon polish is already applied.');return
    objects=[o for o in s.objects if o.type=='MESH' and
             (target_scene is None or any(m and (m.name.startswith('canyon_') or role(m)=='arena02_ground') for m in o.data.materials))]
    palette=json.loads((ROOT/'docs/palette.json').read_text())['environment']
    def swatch(role_name,variant,fallback):
        value=palette.get(role_name,{}).get(variant)
        return tuple(int(value.lstrip('#')[i:i+2],16)/255 for i in (0,2,4)) if value else fallback
    materials={}
    all_materials={m for o in objects for m in o.data.materials if m}
    for old in all_materials:
        key=role(old);new=old.copy();new.name='Review_'+key
        materials[old]=new
        if key in ('clay_top','clay_side','sand','water','wood'):
            filename={'water':'water_surface_2k.png'}.get(key,key+'_2k.png')
            replace_color(new,filename)
        elif key=='arena02_ground':replace_color(new,'arena_ground_baked.png')
        if key in ('lip','lip_side'):
            # Match the sand instead of drawing a brown outline around every pool.
            tint(new,swatch('shoreline','highlight',(.92,.61,.43)) if key=='lip' else swatch('shoreline','base',(.85,.53,.36)))
        if key=='water':
            bsdf(new).inputs['Roughness'].default_value=.58
            bsdf(new).inputs['Metallic'].default_value=0
        if key=='wood':vertex_tint(new)
        if key=='wood_end':vertex_tint(new)
    by_role={role(old):new for old,new in materials.items()}
    wood_light=by_role['wood'].copy();wood_light.name='Review_wood_light'
    replace_color(wood_light,'wood_light_2k.png');vertex_tint(wood_light)
    iron_light=by_role['iron'].copy();iron_light.name='Review_iron_edge'
    tint(iron_light,swatch('iron','edge',(.65,.71,.76)))
    bsdf(iron_light).inputs['Roughness'].default_value=.55
    mesh_copies={};counts={'meshes':0,'bevel_faces_remapped':0,'water_faces_remapped':0,'wood_faces_shaded':0}
    for obj in objects:
        oldmesh=obj.data
        if oldmesh in mesh_copies:
            obj.data=mesh_copies[oldmesh];continue
        mesh=oldmesh.copy();mesh.name='Review_'+oldmesh.name
        open_barrel_rim(mesh)
        mesh_copies[oldmesh]=mesh;obj.data=mesh;counts['meshes']+=1
        keys=[role(m) for m in oldmesh.materials]
        original_indices=[p.material_index for p in mesh.polygons]
        mesh.materials.clear()
        for mat in oldmesh.materials:mesh.materials.append(materials.get(mat,mat))
        for extra in (by_role.get('clay_top'),wood_light,iron_light):
            if extra and extra not in list(mesh.materials):mesh.materials.append(extra)
        # Blender resets polygon slots when the material list is cleared.
        for polygon,index in zip(mesh.polygons,original_indices):polygon.material_index=index
        uv=mesh.uv_layers.active
        if not uv:continue
        prop=any(k in keys for k in ('wood','wood_end','iron'))
        colors=None;bvh=None
        if prop:
            # Runtime consumes COLOR_0; keep the study bake as the first layer.
            for attribute in list(mesh.color_attributes):
                if attribute.name != 'MaterialReview':mesh.color_attributes.remove(attribute)
            colors=mesh.color_attributes.get('MaterialReview') or mesh.color_attributes.new(name='MaterialReview',type='FLOAT_COLOR',domain='CORNER')
            mesh.color_attributes.active_color=colors
            for item in colors.data:item.color=(1,1,1,1)
            bvh=BVHTree.FromPolygons([v.co for v in mesh.vertices],[list(p.vertices) for p in mesh.polygons])
        top=max(v.co.z for v in mesh.vertices)
        # Unique vertex positions share AO work across the small bevel faces.
        ao_cache={}
        for poly in mesh.polygons:
            key=keys[poly.material_index] if poly.material_index<len(keys) else ''
            normal=poly.normal
            if key in ('clay_top','clay_side'):
                up=normal.z>.7
                if up:
                    poly.material_index=list(mesh.materials).index(by_role['clay_top'])
                for li in poly.loop_indices:
                    v=mesh.vertices[mesh.loops[li].vertex_index].co
                    if up:coord=((v.x+.5)*.5,(v.y+.5)*.5)
                    else:
                        tangent=Vector((-normal.y,normal.x))
                        if tangent.length<1e-6:tangent=Vector((1,0))
                        tangent.normalize()
                        coord=((v.x+.5)*tangent.x+(v.y+.5)*tangent.y,max(.001,min(.999,1-(top-v.z))))
                    uv.data[li].uv=coord
                counts['bevel_faces_remapped']+=1
            elif key=='water':
                for li in poly.loop_indices:
                    v=obj.matrix_world@mesh.vertices[mesh.loops[li].vertex_index].co
                    uv.data[li].uv=((v.x+.5)*.5,(v.y+.5)*.5)
                counts['water_faces_remapped']+=1
            if key=='iron' and normal.z>.18:
                poly.material_index=list(mesh.materials).index(iron_light)
            if key not in ('wood','wood_end'):continue
            if key=='wood' and normal.z>.55:
                poly.material_index=list(mesh.materials).index(wood_light)
            tangent=normal.cross(Vector((0,0,1)))
            if tangent.length<.01:tangent=normal.cross(Vector((0,1,0)))
            tangent.normalize();bitangent=normal.cross(tangent).normalized()
            for li in poly.loop_indices:
                vertex=mesh.vertices[mesh.loops[li].vertex_index].co
                cache_key=(tuple(round(v,4) for v in vertex),tuple(round(v,2) for v in normal))
                if cache_key not in ao_cache:
                    occlusion=0
                    start=vertex+normal*.003
                    for k in range(8):
                        angle=k*math.tau/8
                        direction=(normal*.6+tangent*math.cos(angle)*.8+bitangent*math.sin(angle)*.8).normalized()
                        hit,_,_,distance=bvh.ray_cast(start,direction,.13)
                        if hit is not None:occlusion+=max(0,1-distance/.13)/8
                    ao_cache[cache_key]=max(.68,1-.32*occlusion)
                shade=ao_cache[cache_key]*(1 if normal.z>.4 else .94)
                colors.data[li].color=(shade,shade,shade,1)
            counts['wood_faces_shaded']+=1
        mesh.update()
    s['material_review_applied']=True
    s['material_review_counts']=json.dumps(counts)
    if target_scene is None:
        OUT.mkdir(parents=True,exist_ok=True)
        (OUT/'blender_changes.json').write_text(json.dumps(counts,indent=2)+'\n')
    print(json.dumps(counts))
    return counts


def capture(label):
    s=scene();old=bpy.context.window.scene
    settings=(s.render.resolution_x,s.render.resolution_y,s.render.resolution_percentage,s.render.image_settings.file_format)
    try:
        bpy.context.window.scene=s
        s.render.resolution_x=1600;s.render.resolution_y=900;s.render.resolution_percentage=100
        formats=[i.identifier for i in s.render.image_settings.bl_rna.properties['file_format'].enum_items]
        if 'PNG' not in formats:raise RuntimeError('PNG output unavailable')
        s.render.image_settings.file_format='PNG'
        bpy.ops.render.render()
        bpy.data.images['Render Result'].save_render(str(OUT/(label+'.png')),scene=s)
    finally:
        s.render.resolution_x,s.render.resolution_y,s.render.resolution_percentage,s.render.image_settings.file_format=settings
        bpy.context.window.scene=old
    print('Captured',label)


def export():
    s=scene()
    if not s.get('material_review_applied'):raise RuntimeError('Apply the review first')
    old=bpy.context.window.scene
    try:
        bpy.context.window.scene=s
        project=s.haki_project
        project.root=str(PROJECT);project.scene_id=project.pack=SCENE_ID
        project.scene_directory=str(PROJECT/'Assets/Game/Scenes'/SCENE_ID)
        project.python=str(ROOT/'.venv/bin/python');project.engine=str(ROOT/'build/Engine')
        project.import_after_export=True;project.set_entry=True
        errors=[]
        import sys
        editor=next((m for name,m in sys.modules.items() if name.endswith('haki_editor.editor')),None)
        if editor:errors=editor.validate_scene(bpy.context)
        else:raise RuntimeError('Haki editor module must be enabled')
        if errors:raise RuntimeError('\n'.join(errors))
        # Use the add-on's metadata and importer, but export only this scene.
        # Its general export operator otherwise includes every open scene.
        import tempfile
        previous=[]
        prior=s.get('haki')
        prior=prior.to_dict() if hasattr(prior,'to_dict') else prior
        try:
            for obj in s.objects:
                value=obj.get('haki')
                previous.append((obj,value.to_dict() if hasattr(value,'to_dict') else value))
                if editor.authored(obj):obj['haki']=editor.metadata_for(obj)
                elif 'haki' in obj:del obj['haki']
            s['haki']=dict(version=1,script=editor.script_path_for(project.scene_script) if project.scene_script else '',environment=dict(texture=project.skybox_asset or 'engine.texture.environment.qwantani-dusk',intensity=.45,rotationDegrees=0.0))
            with tempfile.TemporaryDirectory(dir=OUT) as temp:
                glb=Path(temp)/'arena.glb'
                result=bpy.ops.export_scene.gltf(filepath=str(glb),export_format='GLB',export_extras=True,export_yup=True,export_cameras=True,export_lights=True,export_import_convert_lighting_mode='RAW',use_selection=False,use_visible=True,use_active_scene=True,export_apply=True,export_vertex_color='ACTIVE',export_all_vertex_colors=False)
                if 'FINISHED' not in result:raise RuntimeError('Study GLB export failed')
                editor.run_import(project,glb,dry_run=True)
                editor.run_import(project,glb)
        finally:
            for obj,value in previous:
                if value is None:
                    if 'haki' in obj:del obj['haki']
                else:obj['haki']=value
            if prior is None:
                if 'haki' in s:del s['haki']
            else:s['haki']=prior
        path=PROJECT/'Assets/Game/Scenes'/SCENE_ID/(SCENE_ID+'.scene.json')
        data=json.loads(path.read_text())
        if isinstance(data.get('environment'),dict):data['environment']['intensity']=.45
        path.write_text(json.dumps(data,indent=2)+'\n')
        bpy.ops.wm.save_as_mainfile(filepath=str(OUT/'arena-02-polished.blend'),copy=True,relative_remap=False)
        print('Saved independent Blender copy and exported runtime scene:',path)
    finally:bpy.context.window.scene=old
