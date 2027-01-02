import bpy, math, sys
from mathutils import Vector
from pathlib import Path
root=Path(sys.argv[sys.argv.index("--")+1])
bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete(use_global=False)
scene=bpy.context.scene
scene.render.engine="CYCLES"
scene.cycles.samples=32
scene.cycles.use_denoising=True
scene.render.threads_mode="FIXED"
scene.render.threads=6
scene.render.resolution_x=396
scene.render.resolution_y=443
scene.render.resolution_percentage=100
scene.render.image_settings.file_format="PNG"
scene.render.image_settings.color_mode="RGBA"
scene.render.film_transparent=False
scene.view_settings.view_transform="AgX"
def mat(n,c,m,r):
 a=bpy.data.materials.new(n);a.use_nodes=True
 p=a.node_tree.nodes.get("Principled BSDF")
 p.inputs["Base Color"].default_value=(*c,1)
 p.inputs["Metallic"].default_value=m
 p.inputs["Roughness"].default_value=r
 p.inputs["Coat Weight"].default_value=.38
 return a
opal=mat("Iridescent opal",(.16,.70,.80),.62,.20)
pink=mat("Rose enamel",(.75,.14,.40),.52,.23)
gold=mat("Rose gold",(.72,.38,.13),.82,.20)
dark=mat("Obsidian",(.018,.008,.045),.3,.18)
back=mat("Velvet",(.045,.018,.090),.12,.68)
def orb(n,loc,scale,ma,facets=False):
 if facets: bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2,radius=1,location=loc)
 else: bpy.ops.mesh.primitive_uv_sphere_add(segments=32,ring_count=20,radius=1,location=loc)
 o=bpy.context.object;o.name=n;o.scale=scale;o.data.materials.append(ma)
 if not facets:
  for f in o.data.polygons:f.use_smooth=True
 return o
def cone(n,loc,r1,r2,dep,ma,rot=(0,0,0)):
 bpy.ops.mesh.primitive_cone_add(vertices=12,radius1=r1,radius2=r2,depth=dep,location=loc,rotation=rot)
 o=bpy.context.object;o.name=n;o.data.materials.append(ma)
 return o
orb("Faceted breast",(0,0,0),(.60,.73,.77),opal,True)
orb("Head",(0,-.44,.61),(.49,.48,.48),pink,True)
for side in (-1,1):
 orb("Eye bezel",(side*.29,-.785,.68),(.15,.10,.17),gold)
 orb("Obsidian eye",(side*.29,-.866,.69),(.105,.075,.12),dark)
 orb("Eye glint",(side*.28,-.927,.75),(.034,.023,.038),mat("Pearl",(.9,.8,.56),.15,.18))
 wing=orb("Crystal wing",(side*.51,.04,.10),(.23,.69,.42),pink,True)
 wing.rotation_euler[0]=-.45
 for k in range(3):
  feather=orb("Cut feather",(side*(.59+k*.025),.08+k*.19,.03-k*.08),(.105,.32,.15),opal,True)
  feather.rotation_euler[0]=-.55
 tail=orb("Tail plume",(side*.19,.79,-.02),(.16,.55,.13),gold,True)
 tail.rotation_euler[2]=side*.28
 cone("Foot",(side*.24,-.15,-.73),.09,.06,.22,gold)
cone("Beak",(0,-.94,.49),.15,0,.34,gold,(math.pi/2,0,0))
for k in range(3):
 orb("Crest",(0,-.34+k*.12,1.0+k*.055),(.09,.18,.19),gold,True)
cone("Plinth",(0,0,-.95),.83,.83,.12,gold)
cone("Enamel base",(0,0,-1.03),.91,.91,.09,dark)
bpy.ops.mesh.primitive_plane_add(size=200,location=(0,0,-1.09))
bpy.context.object.data.materials.append(back)
def aim(o,p):o.rotation_euler=(Vector(p)-o.location).to_track_quat("-Z","Y").to_euler()
bpy.ops.object.camera_add(location=(3.2,-6,3.1))
cam=bpy.context.object;aim(cam,(0,0,.02));cam.data.type="ORTHO";cam.data.ortho_scale=3.15;scene.camera=cam
def light(loc,power,col,size):
 bpy.ops.object.light_add(type="AREA",location=loc)
 o=bpy.context.object;o.data.energy=power;o.data.color=col;o.data.shape="DISK";o.data.size=size;aim(o,(0,0,.1))
light((1,-4,5),650,(1,.76,.54),4)
light((-3,-1,3),500,(.35,.73,1),3)
light((1,3,4),750,(1,.28,.63),3)
scene.world.color=(.12,.12,.12)
scene.render.filepath="//../../data/karasoka/portraits/04.png"
bpy.ops.wm.save_as_mainfile(filepath=str(root/"art/karasoka/prism-finch.blend"))
bpy.ops.render.render(write_still=True)
