"""Assemble the supplied Tripo parts in an independent scene and output file.

Run in the connected Blender with runpy, then call assemble(), render(), save().
Source GLBs and the user's open Blender file are never overwritten.
"""
import hashlib
import json
import math
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Quaternion, Vector
from mathutils.bvhtree import BVHTree
from mathutils.kdtree import KDTree

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'output/characters/3d'
OUT = ROOT / 'output/characters/elastic-brawler/model'
SCENE = 'Elastic Brawler Preview'


def sources():
    s = bpy.data.scenes.get('ElasticBrawler_Assembly')
    if s:
        return s
    s = bpy.data.scenes.new('ElasticBrawler_Assembly')
    old = bpy.context.window.scene
    bpy.context.window.scene = s
    try:
        for path in sorted(SOURCE.glob('*.glb')):
            before = set(s.objects)
            bpy.ops.import_scene.gltf(filepath=str(path))
            for obj in set(s.objects) - before:
                obj.name = path.stem + '_' + obj.name
    finally:
        bpy.context.window.scene = old
    return s


def source_mesh(label):
    return next(o for o in sources().objects if o.type == 'MESH' and o.name.startswith('1_' + label + '_') and (label != 'rig' or len(o.vertex_groups)>0))


def bounds(mesh):
    return (Vector(tuple(min(v.co[k] for v in mesh.vertices) for k in range(3))),
            Vector(tuple(max(v.co[k] for v in mesh.vertices) for k in range(3))))


def clean(mesh):
    bm = bmesh.new()
    bm.from_mesh(mesh)
    before = len(bm.verts)
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=0.000002)
    loose = [v for v in bm.verts if not v.link_faces]
    if loose:
        bmesh.ops.delete(bm, geom=loose, context='VERTS')
    dead = [f for f in bm.faces if f.calc_area() < 1e-12]
    if dead:
        bmesh.ops.delete(bm, geom=dead, context='FACES')
    # Seal only tiny accidental holes; clothing openings are intentionally retained.
    boundary = {e for e in bm.edges if e.is_boundary}
    holes = 0
    while boundary:
        pending = [boundary.pop()]
        group = set(pending)
        while pending:
            edge = pending.pop()
            for vert in edge.verts:
                for other in vert.link_edges:
                    if other in boundary:
                        boundary.remove(other)
                        group.add(other)
                        pending.append(other)
        verts = {v for e in group for v in e.verts}
        if 3 <= len(group) <= 12 and max((v.co - w.co).length for v in verts for w in verts) < .006:
            holes += len(bmesh.ops.holes_fill(bm, edges=list(group), sides=12).get('faces', []))
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    after = len(bm.verts)
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()
    for face in mesh.polygons:
        face.use_smooth = True
    mesh.set_sharp_from_angle(angle=math.radians(55))
    return {'vertices_before': before, 'vertices_after': after, 'tiny_holes_filled': holes}


def clone_mesh(source, label, collection):
    mesh = source.data.copy()
    mesh.name = 'EB_' + label
    mesh.transform(source.matrix_world)
    obj = bpy.data.objects.new('EB_' + label, mesh)
    obj['part_role'] = label
    collection.objects.link(obj)
    mats = []
    for old in mesh.materials:
        mat = old.copy()
        mat.name = 'EB_' + label
        shader = next(n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
        shader.inputs['Roughness'].default_value = .82
        shader.inputs['Metallic'].default_value = 0
        mats.append(mat)
    indices = [p.material_index for p in mesh.polygons]
    mesh.materials.clear()
    for mat in mats:
        mesh.materials.append(mat)
    for poly, index in zip(mesh.polygons, indices):
        poly.material_index = index
    return obj


def groups(obj, names):
    return {name: obj.vertex_groups.get(name) or obj.vertex_groups.new(name=name) for name in names}


def put_weights(obj, index, weights, mapping):
    weights = sorted(((n, w) for n, w in weights.items() if w > .0001), key=lambda t: -t[1])[:4]
    total = sum(w for _, w in weights)
    if total <= 0:
        raise RuntimeError('Unweighted vertex ' + str(index))
    for name, weight in weights:
        mapping[name].add([index], weight / total, 'REPLACE')


def body_weights(body, donor, rig):
    kd = KDTree(len(donor.data.vertices))
    for v in donor.data.vertices:
        kd.insert(donor.matrix_world @ v.co, v.index)
    kd.balance()
    mapping = groups(body, [b.name for b in rig.data.bones])
    maximum = 0
    for v in body.data.vertices:
        _, index, distance = kd.find(v.co)
        maximum = max(maximum, distance)
        weights = {donor.vertex_groups[g.group].name: g.weight for g in donor.data.vertices[index].groups}
        put_weights(body, v.index, weights, mapping)
    if maximum > .0001:
        raise RuntimeError('Body and supplied rig donor do not match: ' + str(maximum))
    return maximum


def surface_weights(body, obj, rig, rigid=None):
    mapping = groups(obj, [b.name for b in rig.data.bones])
    body.data.calc_loop_triangles()
    tris = [tuple(t.vertices) for t in body.data.loop_triangles]
    bvh = BVHTree.FromPolygons([v.co for v in body.data.vertices], tris, all_triangles=True)
    weight_cache = [{body.vertex_groups[g.group].name: g.weight for g in v.groups if body.vertex_groups[g.group].name in mapping} for v in body.data.vertices]
    for v in obj.data.vertices:
        if rigid:
            weights = {rigid(v.co): 1.0}
        else:
            location, _, triangle, _ = bvh.find_nearest(v.co)
            ia, ib, ic = tris[triangle]
            a, b, c = (body.data.vertices[i].co for i in (ia, ib, ic))
            ab, ac, ap = b-a, c-a, location-a
            aa, bb, cc = ab.dot(ab), ab.dot(ac), ac.dot(ac)
            denom = aa*cc-bb*bb
            if abs(denom) < 1e-16:
                bary = (1, 0, 0)
            else:
                y = (cc*ap.dot(ab)-bb*ap.dot(ac))/denom
                z = (aa*ap.dot(ac)-bb*ap.dot(ab))/denom
                bary = (max(0,1-y-z), max(0,y), max(0,z))
            weights = {}
            for index, factor in zip((ia,ib,ic), bary):
                for name, weight in weight_cache[index].items():
                    weights[name] = weights.get(name,0)+factor*weight
        put_weights(obj, v.index, weights, mapping)


def pose_to_a(body, rig):
    modifier = body.modifiers.new('BodyBind', 'ARMATURE')
    modifier.object = rig
    for side, angle in [('Left',25),('Right',-25)]:
        bone = rig.pose.bones['mixamorig:'+side+'Arm']
        basis = rig.matrix_world.to_3x3() @ bone.bone.matrix_local.to_3x3()
        axis = basis.inverted() @ Vector((0,1,0))
        bone.rotation_mode = 'QUATERNION'
        bone.rotation_quaternion = Quaternion(axis.normalized(), math.radians(angle))
    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action='DESELECT')
    body.select_set(True)
    bpy.context.view_layer.objects.active = body
    bpy.ops.object.modifier_apply(modifier=modifier.name)
    body.select_set(False)
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='POSE')
    bpy.ops.pose.armature_apply(selected=False)
    bpy.ops.object.mode_set(mode='OBJECT')
    bpy.context.view_layer.update()


def fit_jacket(mesh, body):
    """Raise shoulder caps and clear the skin while retaining loose cuffs/hem."""
    for v in mesh.vertices:
        x,z=abs(v.co.x),v.co.z
        shoulder=max(0,1-abs(x-.165)/.125)*max(0,min(1,(z-.47)/.10))
        v.co.z += .060*shoulder
    mesh.update()
    body.data.calc_loop_triangles()
    tree=BVHTree.FromPolygons([v.co for v in body.data.vertices],[tuple(t.vertices) for t in body.data.loop_triangles],all_triangles=True)
    # Keep inner and outer garment surfaces separated instead of flattening both.
    for _ in range(2):
        normals=[v.normal.copy() for v in mesh.vertices]
        for v,cloth_normal in zip(mesh.vertices,normals):
            point,normal,_,distance=tree.find_nearest(v.co)
            signed=(v.co-point).dot(normal)
            clearance=.004 if cloth_normal.dot(normal)>0 else .002
            if signed<clearance and distance<.085:
                v.co=point+normal*clearance
        mesh.update()


def connected_parts(mesh):
    adjacency=[set() for v in mesh.vertices]
    for edge in mesh.edges:
        a,b=edge.vertices
        adjacency[a].add(b);adjacency[b].add(a)
    seen=set()
    for index in range(len(adjacency)):
        if index in seen:continue
        todo=[index];part=set()
        while todo:
            item=todo.pop()
            if item in part:continue
            part.add(item);todo.extend(adjacency[item]-part)
        seen.update(part)
        yield part


def fit_buttons(mesh, jacket):
    # Discard the generated display/support rod between the three real buttons.
    small=[i for part in connected_parts(mesh) if len(part)<300 for i in part]
    if small:
        bm=bmesh.new();bm.from_mesh(mesh);bm.verts.ensure_lookup_table()
        bmesh.ops.delete(bm,geom=[bm.verts[i] for i in small],context='VERTS')
        bm.to_mesh(mesh);bm.free();mesh.update()
    jacket.data.calc_loop_triangles()
    tree=BVHTree.FromPolygons([v.co for v in jacket.data.vertices],[tuple(t.vertices) for t in jacket.data.loop_triangles],all_triangles=True)
    for part in connected_parts(mesh):
        verts=[mesh.vertices[i] for i in part]
        centre=sum((v.co for v in verts),Vector())/len(verts)
        hit,_,_,_=tree.ray_cast(Vector((centre.x,-1,centre.z)),Vector((0,1,0)),2)
        if hit is not None:
            back=max(v.co.y for v in verts)
            for v in verts:v.co.y+=hit.y-back-.0015
    mesh.update()


def remove_covered_skin(body, rig):
    # Sleeves replace the covered skin surface, preventing skin/cloth z-fighting.
    # Hands, exposed forearms, neck and chest remain intact.
    bm=bmesh.new();bm.from_mesh(body.data)
    covered=[]
    segments=[]
    for side in ('Left','Right'):
        upper,fore,hand=[rig.matrix_world@rig.data.bones['mixamorig:'+side+name].head_local for name in ('Arm','ForeArm','Hand')]
        segments.extend([(upper,fore,.075),(fore,fore.lerp(hand,.48),.055)])
    for face in bm.faces:
        c=face.calc_center_median()
        if abs(c.x)<.075 or c.z<.46:continue
        for start,end,radius in segments:
            line=end-start
            t=max(0,min(1,(c-start).dot(line)/line.length_squared))
            if (c-(start+line*t)).length<radius:
                covered.append(face);break
    count=len(covered)
    bmesh.ops.delete(bm,geom=covered,context='FACES')
    loose=[v for v in bm.verts if not v.link_faces]
    if loose:bmesh.ops.delete(bm,geom=loose,context='VERTS')
    bm.to_mesh(body.data);bm.free();body.data.update()
    return count


def studio(scene):
    collection = bpy.data.collections.new('Preview Studio')
    scene.collection.children.link(collection)
    world = bpy.data.worlds.new('EB_StudioWorld')
    world.use_nodes = True
    world.node_tree.nodes.get('Background').inputs[0].default_value = (.65,.65,.65,1)
    world.node_tree.nodes.get('Background').inputs[1].default_value = .4
    scene.world = world
    floor_mesh = bpy.data.meshes.new('EB_StudioFloor')
    floor_mesh.from_pydata([(-200,-200,-.006),(200,-200,-.006),(200,200,-.006),(-200,200,-.006)],[],[(0,1,2,3)])
    floor = bpy.data.objects.new('StudioFloor',floor_mesh)
    collection.objects.link(floor)
    mat = bpy.data.materials.new('EB_StudioFloor')
    mat.use_nodes = True
    shader = next(n for n in mat.node_tree.nodes if n.type=='BSDF_PRINCIPLED')
    shader.inputs['Base Color'].default_value=(.76,.74,.73,1)
    shader.inputs['Roughness'].default_value=.9
    floor.data.materials.append(mat)
    for name,location,power,size in [('Key',(3,-4,5),320,4),('Fill',(-3,-2,3),150,4),('Rim',(2,3,4),240,3)]:
        light=bpy.data.lights.new('EB_'+name,'AREA')
        light.energy=power;light.shape='DISK';light.size=size
        obj=bpy.data.objects.new(light.name,light);collection.objects.link(obj)
        obj.location=location;obj.rotation_euler=(Vector((0,0,.9))-obj.location).to_track_quat('-Z','Y').to_euler()
    camera=bpy.data.cameras.new('EB_PreviewCamera')
    obj=bpy.data.objects.new(camera.name,camera);collection.objects.link(obj)
    scene.camera=obj;camera.type='ORTHO';camera.ortho_scale=2.2
    scene.render.resolution_x=1200;scene.render.resolution_y=1400;scene.render.resolution_percentage=100
    scene.render.image_settings.file_format='PNG'
    scene.view_settings.view_transform='Standard'
    scene.view_settings.exposure=-.3
    return collection


def assemble():
    if bpy.data.scenes.get(SCENE):
        raise RuntimeError('Assembly already exists; inspect it before rebuilding')
    OUT.mkdir(parents=True,exist_ok=True)
    source=sources()
    donor=source_mesh('rig')
    original_rig=next(o for o in source.objects if o.type=='ARMATURE')
    scene=bpy.data.scenes.new(SCENE)
    bpy.context.window.scene=scene
    scene['elastic_brawler_assembly']=1
    asset=bpy.data.collections.new('Character Asset')
    scene.collection.children.link(asset)
    rig=original_rig.copy();rig.data=original_rig.data.copy();rig.parent=None
    rig.name='ElasticBrawler_Rig';rig.matrix_world=original_rig.matrix_world.copy()
    asset.objects.link(rig)
    for bone in rig.pose.bones:
        bone.custom_shape=None
    rig.show_in_front=True
    body=clone_mesh(source_mesh('body'),'Body',asset)
    cleanup={'Body':clean(body.data)}
    match=body_weights(body,donor,rig)
    pose_to_a(body,rig)
    body.data.transform(Matrix.Translation((0,0,.012)))
    rig.matrix_world.translation.z += .012
    body.data.update()
    parts=[body]
    # Fitting values are in the source body's normalized 1m reference space.
    specs={
        'jacket': ((.68,.68,.58),(0,0,.382)),
        'shorts': ((.34,.34,.34),(0,0,.227)),
        'belt': ((.34,.34,.38),(0,0,.292)),
        'jacket-buttons': ((.17,.12,.14),(-.083,-.112,.525)),
        'sandals': ((1,1,1),(0,0,0)),
    }
    for name,(scale,offset) in specs.items():
        obj=clone_mesh(source_mesh(name),name.replace('-','_').title(),asset)
        cleanup[name]=clean(obj.data)
        for v in obj.data.vertices:
            p=v.co.copy()
            if name=='belt':p=Matrix.Rotation(math.radians(60),3,'Z')@p
            if name=='sandals':
                side=1 if p.x>0 else -1
                p=Vector(((p.x-side*.255)*.31+side*.105,p.y*.26-.038,p.z*.18+max(0,p.z-.08)*.22))
            else:p=Vector(tuple(p[k]*scale[k]+offset[k] for k in range(3)))
            if name=='belt':
                p.x*=.90
                if p.y>0:p.y*=.52
            v.co=p
        obj.data.update()
        if name=='jacket':fit_jacket(obj.data,body)
        if name=='jacket-buttons':fit_buttons(obj.data,next(p for p in parts if p.get('part_role')=='Jacket'))
        if name=='belt':surface_weights(body,obj,rig,rigid=lambda p:'mixamorig:Hips')
        elif name=='sandals':surface_weights(body,obj,rig,rigid=lambda p:'mixamorig:LeftFoot' if p.x>0 else 'mixamorig:RightFoot')
        else:surface_weights(body,obj,rig)
        parts.append(obj)
    cleanup['covered_skin_faces_removed']=remove_covered_skin(body,rig)
    for obj in parts:
        group=obj.vertex_groups.new(name='Part_'+obj['part_role'])
        group.add(list(range(len(obj.data.vertices))),1,'REPLACE')
    bpy.ops.object.select_all(action='DESELECT')
    for obj in parts:obj.select_set(True)
    bpy.context.view_layer.objects.active=body
    bpy.ops.object.join()
    body.name='ElasticBrawler_Mesh';body.data.name='ElasticBrawler_Mesh'
    final_fit(body)
    modifier=body.modifiers.new('Character Skin','ARMATURE');modifier.object=rig
    root=bpy.data.objects.new('ElasticBrawler',None);asset.objects.link(root)
    root.empty_display_type='PLAIN_AXES';root.empty_display_size=.15
    for obj in (body,rig):
        matrix=obj.matrix_world.copy();obj.parent=root;obj.matrix_world=matrix
    matrix=body.matrix_world.copy();body.parent=rig;body.matrix_world=matrix
    lo,hi=bounds(body.data)
    root.scale=(1.8/hi.z,)*3
    root['height_metres']=1.8;root['forward_axis']='-Y';root['source']='Tripo parts supplied by user'
    root['bind_pose']='A-pose; supplied Mixamo-compatible skeleton retained'
    studio(scene)
    scene['assembly_report']=json.dumps({'cleanup':cleanup,'maximum_body_weight_transfer_distance':match,'source_hashes':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in SOURCE.glob('*.glb')}})
    bpy.context.view_layer.update()
    print(scene['assembly_report'])
    return scene


def final_fit(obj):
    if obj.get('final_fit'):return
    belt=obj.vertex_groups['Part_Belt'].index
    for v in obj.data.vertices:
        if not any(g.group==belt for g in v.groups):continue
        # Seat the rear/side band beneath the jacket; carry knot and tails forward.
        side=max(0,min(1,(v.co.x-.035)/.08))
        front=max(0,min(1,-v.co.y/.025))
        v.co.x*=.75
        v.co.y-=.065*side*front
    bm=bmesh.new();bm.from_mesh(obj.data)
    deform=bm.verts.layers.deform.active
    body=obj.vertex_groups['Part_Body'].index
    hidden=[]
    for face in bm.faces:
        if not all(v[deform].get(body,0)>.5 for v in face.verts):continue
        p=face.calc_center_median()
        if .04<abs(p.x)<.095 and p.y>.02 and .63<p.z<.67:hidden.append(face)
    if hidden:bmesh.ops.delete(bm,geom=hidden,context='FACES')
    loose=[v for v in bm.verts if not v.link_faces]
    if loose:bmesh.ops.delete(bm,geom=loose,context='VERTS')
    flat=[f for f in bm.faces if f.calc_area()<1e-12]
    if flat:bmesh.ops.delete(bm,geom=flat,context='FACES')
    bm.to_mesh(obj.data);bm.free();obj.data.update()
    obj['final_fit']=1


def render(name='preview-three-quarter', direction=(2,-4,1.5)):
    scene=bpy.data.scenes[SCENE]
    bpy.context.window.scene=scene
    target=Vector((0,0,.9))
    scene.camera.location=target+Vector(direction)
    scene.camera.rotation_euler=(target-scene.camera.location).to_track_quat('-Z','Y').to_euler()
    scene.render.filepath=str(OUT/(name+'.png'))
    bpy.ops.render.render(write_still=True)
    print('Rendered',name)


def save():
    scene=bpy.data.scenes[SCENE]
    rig=next(o for o in scene.objects if o.type=='ARMATURE')
    mesh=next(o for o in scene.objects if o.name=='ElasticBrawler_Mesh')
    matrix=mesh.matrix_world.copy();mesh.parent=rig;mesh.matrix_world=matrix
    rig.data.name='ElasticBrawler_Skeleton'
    for material in mesh.data.materials:
        material.name='ElasticBrawler_'+material.name.removeprefix('ElasticBrawler_').removeprefix('EB_').split('.')[0]
    rig.show_in_front=False
    collection=next(c for c in scene.collection.children if mesh.name in c.objects)
    collection.name='ElasticBrawler_Character'
    collection.asset_mark()
    collection.asset_data.description='Assembled textured elastic brawler, 1.8m, supplied 65-bone rig; -Y forward.'
    for mat in mesh.data.materials:
        for node in mat.node_tree.nodes:
            if node.type=='TEX_IMAGE' and node.image and not node.image.packed_file:
                node.image.pack()
    destination=OUT/'elastic-brawler-polished.blend'
    bpy.data.libraries.write(str(destination),{scene},fake_user=True,compress=True)
    print('Saved separate Blender asset:',destination)


def verify():
    scene=bpy.data.scenes[SCENE]
    bpy.context.window.scene=scene
    rig=next(o for o in scene.objects if o.type=='ARMATURE')
    obj=next(o for o in scene.objects if o.name=='ElasticBrawler_Mesh')
    mesh=obj.data
    bone_names={b.name for b in rig.data.bones}
    weighted=[]
    bad=[]
    for v in mesh.vertices:
        weights=[g.weight for g in v.groups if obj.vertex_groups[g.group].name in bone_names and g.weight>0.00001]
        weighted.append(len(weights))
        if not weights or abs(sum(weights)-1)>.0002 or len(weights)>4:bad.append(v.index)
    if bad:raise RuntimeError('Invalid skin weights: '+str(bad[:10]))
    if any(not math.isfinite(x) for v in mesh.vertices for x in v.co):raise RuntimeError('Invalid vertex coordinates')
    if not mesh.uv_layers:raise RuntimeError('Missing UVs')
    if any(not math.isfinite(x) for item in mesh.uv_layers.active.data for x in item.uv):raise RuntimeError('Invalid UV coordinates')
    mesh.calc_loop_triangles()
    bm=bmesh.new();bm.from_mesh(mesh)
    topology={'loose_vertices':sum(not v.link_faces for v in bm.verts),'loose_edges':sum(not e.link_faces for e in bm.edges),'boundary_edges':sum(e.is_boundary for e in bm.edges),'degenerate_faces':sum(f.calc_area()<1e-12 for f in bm.faces)}
    bm.free()
    if topology['loose_vertices'] or topology['loose_edges'] or topology['degenerate_faces']:
        raise RuntimeError('Geometry cleanup incomplete: '+str(topology))
    bpy.context.view_layer.update()
    depsgraph=bpy.context.evaluated_depsgraph_get()
    evaluated=obj.evaluated_get(depsgraph)
    neutral=[evaluated.matrix_world@v.co for v in evaluated.data.vertices]
    rest_error=max((evaluated.data.vertices[i].co-v.co).length for i,v in enumerate(mesh.vertices))
    if rest_error>.0001:raise RuntimeError('Rest pose offset: '+str(rest_error))
    test_bones=[('LeftArm',(0,1,0),-30),('LeftForeArm',(0,0,1),-45),('RightUpLeg',(1,0,0),-20),('RightLeg',(1,0,0),30)]
    try:
        for name,axis,angle in test_bones:
            bone=rig.pose.bones['mixamorig:'+name]
            basis=rig.matrix_world.to_3x3()@bone.bone.matrix_local.to_3x3()
            bone.rotation_mode='QUATERNION'
            bone.rotation_quaternion=Quaternion((basis.inverted()@Vector(axis)).normalized(),math.radians(angle))
        bpy.context.view_layer.update()
        posed=obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
        positions=[posed.matrix_world@v.co for v in posed.data.vertices]
        travel=max((a-b).length for a,b in zip(neutral,positions))
        if travel<.02:raise RuntimeError('Rig motion check did not move the character')
        render('preview-rig-check',(2,-4,1.5))
    finally:
        for name,_,_ in test_bones:rig.pose.bones['mixamorig:'+name].rotation_quaternion=Quaternion()
        bpy.context.view_layer.update()
    report=json.loads(scene['assembly_report'])
    for name,digest in report['source_hashes'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest()!=digest:
            raise RuntimeError('Source GLB changed: '+name)
    images={n.image.name:list(n.image.size) for m in mesh.materials for n in m.node_tree.nodes if n.type=='TEX_IMAGE' and n.image}
    report.update({'mesh_objects':1,'bones':len(rig.data.bones),'vertices':len(mesh.vertices),'triangles':len(mesh.loop_triangles),'material_slots':len(mesh.materials),'height_metres':max(v.z for v in neutral)-min(v.z for v in neutral),'max_bone_influences':max(weighted),'weight_errors':0,'rest_pose_error':rest_error,'rig_check_max_vertex_motion_metres':travel,'topology':topology,'textures':images,'notes':['Hidden upper-arm skin is intentionally removed inside the modeled sleeves. These protected clothing seams are not watertight.','Skinning is retained; production gameplay clips, stretch deformation and Haki shaders are not created by this assembly pass.','Geometry and UVs are preserved per clothing part; the final object has several material slots.']})
    (OUT/'assembly.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({k:report[k] for k in ('bones','vertices','triangles','height_metres','max_bone_influences','topology','rig_check_max_vertex_motion_metres')}))
    return report


def export():
    scene=bpy.data.scenes[SCENE]
    bpy.context.window.scene=scene
    bpy.ops.object.select_all(action='DESELECT')
    mesh=next(o for o in scene.objects if o.name=='ElasticBrawler_Mesh')
    collection=next(c for c in scene.collection.children if mesh.name in c.objects)
    for o in collection.objects:o.select_set(True)
    bpy.context.view_layer.objects.active=mesh
    destination=OUT/'elastic-brawler-polished.glb'
    result=bpy.ops.export_scene.gltf(filepath=str(destination),export_format='GLB',use_selection=True,use_active_scene=True,export_yup=True,export_animations=False,export_skins=True,export_apply=False,export_extras=True)
    if 'FINISHED' not in result:raise RuntimeError('Character GLB export failed')
    print('Exported standalone character:',destination)

