import bpy,sys,math
from mathutils import Vector
from pathlib import Path
root=Path(sys.argv[sys.argv.index("--")+1])
bpy.ops.object.select_all(action="SELECT");bpy.ops.object.delete(use_global=False)
s=bpy.context.scene;s.render.engine="CYCLES";s.cycles.samples=32;s.cycles.use_denoising=True
s.render.threads_mode="FIXED";s.render.threads=6
s.render.resolution_x=396;s.render.resolution_y=443;s.render.resolution_percentage=100
s.render.image_settings.file_format="PNG";s.render.image_settings.color_mode="RGBA"
s.view_settings.view_transform="AgX"
def mat(n,c,metal=0,rough=.36):
 m=bpy.data.materials.new(n);m.diffuse_color=(*c,1);m.use_nodes=True
 p=m.node_tree.nodes.get("Principled BSDF");p.inputs["Base Color"].default_value=(*c,1)
 p.inputs["Metallic"].default_value=metal;p.inputs["Roughness"].default_value=rough
 return m
fur=mat("Warm gray fur",(.24,.18,.15));cream=mat("Cream muzzle",(.59,.45,.32))
pink=mat("Rose ears",(.72,.29,.34));red=mat("Cherry cap",(.60,.025,.055),.15)
dark=mat("Moustache",(.035,.018,.012));eye=mat("Eye",(.012,.008,.016),.25,.16)
gold=mat("Brass",(.7,.34,.10),.72,.22);vel=mat("Velvet",(.046,.018,.085))
cheese=mat("Cheese",(.95,.56,.12));pep=mat("Pepperoni",(.58,.04,.035))
def orb(n,loc,scale,m):
 bpy.ops.mesh.primitive_uv_sphere_add(segments=32,ring_count=20,location=loc)
 o=bpy.context.object;o.name=n;o.scale=scale;o.data.materials.append(m)
 for f in o.data.polygons:f.use_smooth=True
 return o
def tube(n,pts,r,m):
 c=bpy.data.curves.new(n,"CURVE");c.dimensions="3D";c.resolution_u=16;c.bevel_depth=r;c.bevel_resolution=4
 sp=c.splines.new("BEZIER");sp.bezier_points.add(len(pts)-1)
 for j,(q,co) in enumerate(zip(sp.bezier_points,pts)):
  q.co=co;q.handle_left_type="AUTO";q.handle_right_type="AUTO"
  q.radius=0.45 if j==len(pts)-1 else 1
 o=bpy.data.objects.new(n,c);bpy.context.collection.objects.link(o);o.data.materials.append(m)
def cyl(n,loc,r,d,m):
 bpy.ops.mesh.primitive_cylinder_add(vertices=64,radius=r,depth=d,location=loc)
 o=bpy.context.object;o.name=n;o.data.materials.append(m)
 b=o.modifiers.new("Soft edge","BEVEL");b.width=.035;b.segments=3
orb("Body",(0,.08,-.18),(.60,.46,.72),fur)
orb("Belly",(0,-.28,-.23),(.41,.22,.51),cream)
orb("Head",(0,-.24,.52),(.63,.47,.49),fur)
for side in (-1,1):
 orb("Ear",(side*.49,-.12,.83),(.25,.15,.30),fur)
 orb("Inner ear",(side*.49,-.245,.84),(.18,.065,.23),pink)
 orb("Eye",(side*.26,-.628,.63),(.105,.071,.135),eye)
 orb("Glint",(side*.26-.025,-.69,.69),(.028,.018,.035),cream)
 orb("Muzzle",(side*.21,-.62,.36),(.26,.23,.20),cream)
 tube("Moustache",[(side*.02,-.83,.33),(side*.23,-.87,.27),(side*.48,-.78,.30),(side*.56,-.73,.41)],.065,dark)
 for j in range(3):
  tube("Whisker",[(side*.27,-.79,.37+j*.05),(side*.55,-.81,.36+j*.075),(side*.79,-.76,.32+j*.11)],.012,dark)
 orb("Foot",(side*.30,-.10,-.79),(.22,.29,.12),pink)
orb("Nose",(0,-.83,.46),(.16,.13,.13),pink)
orb("Cap crown",(0,-.20,.97),(.52,.42,.23),red)
orb("Cap brim",(0,-.59,.89),(.47,.26,.065),red)
orb("Cap button",(0,-.20,1.19),(.075,.075,.04),gold)
tube("Tail",[(.31,.36,-.46),(.83,.48,-.46),(1.00,.32,-.11),(.86,.15,.06)],.065,pink)
orb("Left arm",(-.48,-.28,-.18),(.18,.25,.35),fur)
orb("Right arm",(.48,-.28,-.18),(.18,.25,.35),fur)
# A triangular slice held at the side, with a curved crust and pepperoni.
v=[(-.91,-.58,.19),(-.56,-.58,.29),(-.60,-.58,-.34),
   (-.91,-.48,.19),(-.56,-.48,.29),(-.60,-.48,-.34)]
me=bpy.data.meshes.new("Slice");me.from_pydata(v,[],[(0,1,2),(5,4,3),(0,3,4,1),(1,4,5,2),(2,5,3,0)]);me.update()
ob=bpy.data.objects.new("Pizza slice",me);bpy.context.collection.objects.link(ob);ob.data.materials.append(cheese)
tube("Crust",[v[0],(-.76,-.59,.26),v[1]],.055,gold)
for x,z in [(-.78,.13),(-.67,.16),(-.67,-.03)]:
 orb("Pepperoni",(x,-.605,z),(.05,.028,.05),pep)
cyl("Gilt plinth",(0,0,-.95),.80,.13,gold);cyl("Enamel plinth",(0,0,-1.04),.88,.10,vel)
bpy.ops.mesh.primitive_plane_add(size=200,location=(0,0,-1.10));bpy.context.object.data.materials.append(vel)
def aim(o,p):o.rotation_euler=(Vector(p)-o.location).to_track_quat("-Z","Y").to_euler()
bpy.ops.object.camera_add(location=(2.8,-6,2.4));cam=bpy.context.object;aim(cam,(0,-.1,.05))
cam.data.type="ORTHO";cam.data.ortho_scale=3.65;s.camera=cam
for loc,power,col,size in [((1,-4,5),650,(1,.76,.54),4),((-3,-1,3),500,(.35,.73,1),3),((1,3,4),750,(1,.28,.63),3)]:
 bpy.ops.object.light_add(type="AREA",location=loc);o=bpy.context.object;o.data.energy=power;o.data.color=col;o.data.shape="DISK";o.data.size=size;aim(o,(0,0,.1))
s.world.color=(.12,.12,.12);s.render.filepath="//../../data/karasoka/portraits/03.png"
bpy.ops.wm.save_as_mainfile(filepath=str(root/"art/karasoka/rat-dad.blend"))
bpy.ops.render.render(write_still=True)
