# SPDX-License-Identifier: GPL-3.0-or-later
"""Render Karasoka's nine enamel table tiles in Blender (4.5 LTS).
Usage: blender -b -t 8 -P tools/build_karasoka_table_blender.py -- OUTPUT_DIR
The atlas and editable scene are written to OUTPUT_DIR. Crop the 3x3 atlas
into square tiles in row-major order for data/karasoka/table/.
"""
import bpy, math, os, sys
from mathutils import Vector
from math import sin, cos, pi
out=sys.argv[sys.argv.index("--")+1]
os.makedirs(out,exist_ok=True)
bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete(use_global=False)
scene=bpy.context.scene
scene.render.engine="CYCLES"
scene.cycles.samples=32
scene.cycles.use_denoising=True
scene.render.threads_mode="FIXED"
scene.render.threads=8
scene.render.resolution_x=1200
scene.render.resolution_y=1200
scene.render.resolution_percentage=100
scene.render.image_settings.file_format="PNG"
scene.render.image_settings.color_mode="RGBA"
scene.render.film_transparent=True
scene.view_settings.view_transform="AgX"
try: scene.view_settings.look="AgX - Medium High Contrast"
except TypeError: pass
scene.world.color=(.20,.20,.20)

def material(name,color,metal=0,rough=.4,emission=0):
    m=bpy.data.materials.new(name);m.diffuse_color=(*color,1);m.use_nodes=True
    p=m.node_tree.nodes.get("Principled BSDF")
    p.inputs["Base Color"].default_value=(*color,1)
    p.inputs["Metallic"].default_value=metal
    p.inputs["Roughness"].default_value=rough
    p.inputs["Coat Weight"].default_value=.28
    if emission:
        p.inputs["Emission Color"].default_value=(*color,1)
        p.inputs["Emission Strength"].default_value=emission
    return m
gold=material("Antique rose gold",(.70,.35,.12),.78,.22)
cream=material("Vanilla enamel",(.95,.76,.40),.25,.24)
pink=material("Strawberry enamel",(.74,.12,.31),.35,.25)
mint=material("Mint phosphor",(.10,.68,.61),.32,.25,.12)
ink=material("Deep ink",(.018,.009,.045),.30,.29)
velvets=[]
for j,c in enumerate(((.037,.009,.060),(.026,.012,.078),(.046,.009,.038))):
    m=material("Velvet "+str(j),c,.12,.65)
    nt=m.node_tree; p=nt.nodes.get("Principled BSDF")
    p.inputs["Coat Weight"].default_value=.06
    noise=nt.nodes.new("ShaderNodeTexNoise");noise.inputs["Scale"].default_value=190
    noise.inputs["Detail"].default_value=2
    bump=nt.nodes.new("ShaderNodeBump");bump.inputs["Strength"].default_value=.16
    bump.inputs["Distance"].default_value=.009
    nt.links.new(noise.outputs["Fac"],bump.inputs["Height"]);nt.links.new(bump.outputs["Normal"],p.inputs["Normal"])
    velvets.append(m)

def box(name,loc,dim,mat,bevel=.03):
    bpy.ops.mesh.primitive_cube_add(size=1,location=loc)
    o=bpy.context.object;o.name=name;o.dimensions=dim
    bpy.ops.object.transform_apply(location=False,rotation=False,scale=True)
    o.data.materials.append(mat)
    b=o.modifiers.new("Soft machined edges","BEVEL");b.width=bevel;b.segments=5
    n=o.modifiers.new("Corner normals","WEIGHTED_NORMAL");n.keep_sharp=True
    return o
def bead(loc,scale,mat):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=20,ring_count=12,location=loc)
    o=bpy.context.object;o.scale=scale;o.data.materials.append(mat)
    for p in o.data.polygons:p.use_smooth=True
    return o
def line(name,pts,mat,r=.01,cyclic=False):
    c=bpy.data.curves.new(name,"CURVE");c.dimensions="3D";c.resolution_u=16
    c.bevel_depth=r;c.bevel_resolution=3
    sp=c.splines.new("POLY");sp.points.add(len(pts)-1)
    for p,co in zip(sp.points,pts):p.co=(*co,1)
    sp.use_cyclic_u=cyclic
    ob=bpy.data.objects.new(name,c);bpy.context.collection.objects.link(ob);ob.data.materials.append(mat)
def outline(x,y,z,r,mat):
    pts=[];a=.395;rr=.065
    for cx,cy,start in ((a-rr,a-rr,0),(-a+rr,a-rr,pi/2),(-a+rr,-a+rr,pi),(a-rr,-a+rr,3*pi/2)):
        for k in range(9):
            t=start+k*pi/16
            pts.append((x+cx+rr*cos(t),y+cy+rr*sin(t),z))
    line("Enamel inlay",pts,mat,r,True)
def polygon(name,x,y,z,coords,mat,depth=.025):
    verts=[(x+a,y+b,z+d) for d in (0,depth) for a,b in coords];n=len(coords)
    faces=[tuple(range(n-1,-1,-1)),tuple(range(n,n*2))]
    faces += [(k,(k+1)%n,(k+1)%n+n,k+n) for k in range(n)]
    me=bpy.data.meshes.new(name);me.from_pydata(verts,[],faces);me.update()
    o=bpy.data.objects.new(name,me);bpy.context.collection.objects.link(o);o.data.materials.append(mat)
    b=o.modifiers.new("Enamel roundover","BEVEL");b.width=.009;b.segments=3
    o.modifiers.new("Normals","WEIGHTED_NORMAL")
def star(x,y,z,rad,mat,points=5):
    coords=[(sin(k*pi/points)*rad*(1 if k%2==0 else .48),
             cos(k*pi/points)*rad*(1 if k%2==0 else .48)) for k in range(points*2)]
    polygon("Star charm",x,y,z,coords,mat)
def heart(x,y,z):
    pts=[]
    for k in range(80):
        t=2*pi*k/80
        pts.append((.010*16*sin(t)**3,.010*(13*cos(t)-5*cos(2*t)-2*cos(3*t)-cos(4*t))))
    polygon("Heart charm",x,y,z,pts,pink)
def moon(x,y,z):
    # Rounded crescent silhouette, open toward the upper right.
    pts=[]
    for k in range(41):
        t=pi/3+(4*pi/3)*k/40;pts.append((.19*cos(t),.19*sin(t)))
    for k in range(41):
        t=5*pi/3-(4*pi/3)*k/40
        pts.append((.075+.115*cos(t),.025+.115*sin(t)))
    polygon("Moon charm",x,y,z,pts,cream)
def face(x,y,z):
    box("Pocket CRT", (x,y,z+.035),(.36,.27,.085),gold,.06)
    box("Glass", (x,y,z+.082),(.29,.20,.032),ink,.045)
    for dx in (-.064,.064):bead((x+dx,y+.025,z+.108),(.025,.040,.018),mint)
    line("Smile",[(x+.065*cos(t),y-.008-.048*sin(t),z+.11) for t in [pi*k/18 for k in range(19)]],cream,.008)
    line("Antenna",[(x,y+.14,z+.04),(x+.045,y+.21,z+.045)],gold,.012)
    bead((x+.045,y+.215,z+.05),(.025,.025,.022),pink)
def record(x,y,z):
    bead((x,y,z+.015),(.18,.18,.035),ink)
    for r in (.075,.105,.14,.165):
        line("Record groove",[(x+r*cos(2*pi*k/64),y+r*sin(2*pi*k/64),z+.045) for k in range(64)],gold,.004,True)
    bead((x,y,z+.05),(.053,.053,.018),pink)
def orb(x,y,z):
    bead((x,y,z+.06),(.16,.16,.09),mint)
    line("Saturn ring",[(x+.215*cos(2*pi*k/64),y+.08*sin(2*pi*k/64),z+.09+.025*sin(2*pi*k/64)) for k in range(64)],gold,.012,True)
def crown(x,y,z):
    polygon("Crown",x,y,z,[(-.18,-.11),(-.20,.12),(-.08,.035),(0,.18),(.08,.035),(.20,.12),(.18,-.11)],gold)
    for dx in (-.11,0,.11):bead((x+dx,y-.055,z+.04),(.024,.024,.018),pink)
def dice(x,y,z):
    box("Die", (x,y,z+.045),(.30,.30,.10),cream,.055)
    for dx,dy in ((-.07,-.07),(0,0),(.07,.07)):
        bead((x+dx,y+dy,z+.097),(.025,.025,.012),ink)
def comet(x,y,z):
    for k in range(3):
        line("Comet trail",[(x-.20,y-.10+k*.055,z+.015),(x-.02,y-.02+k*.055,z+.02)],gold,.008)
    star(x+.08,y+.04,z+.02,.12,cream,4)
def tiny_expression(x,y,z):
    for dx in (-.045,.045):
        bead((x+dx,y+.025,z),(.014,.022,.010),ink)
        bead((x+dx*1.65,y-.018,z),(.021,.011,.007),pink)
    line("Little smile",[(x+.032*cos(pi*k/16),y-.018-.020*sin(pi*k/16),z+.003) for k in range(17)],ink,.005)
def starface(x,y,z):
    star(x,y,z,.19,cream);tiny_expression(x,y,z+.032)
def heartface(x,y,z):
    heart(x,y,z);tiny_expression(x,y,z+.032)
def moonface(x,y,z):
    moon(x,y,z)
    bead((x-.100,y+.025,z+.032),(.016,.022,.010),ink)
    bead((x-.075,y-.018,z+.032),(.022,.011,.007),pink)
    line("Moon smile",[(x-.11,y-.020,z+.034),(x-.095,y-.033,z+.034),(x-.078,y-.029,z+.034)],ink,.005)
icons=[starface,moonface,heartface,face,record,orb,crown,dice,comet]
for i,icon in enumerate(icons):
    x=(i%3-1)*1.0;y=(1-i//3)*1.0
    box("Gold-backed tile %d"%i,(x,y,0),(.94,.94,.105),gold,.055)
    box("Velvet inset %d"%i,(x,y,.060),(.88,.88,.055),velvets[i%3],.046)
    outline(x,y,.092,.007,gold)
    # Tiny stamped corner rivets and alternating embroidered stitches.
    for dx in (-.35,.35):
        for dy in (-.35,.35):
            bead((x+dx,y+dy,.095),(.020,.020,.012),cream)
    for k in range(7):
        t=-.25+k*.0833
        for dy in (-.345,.345):
            line("Stitch",[(x+t-.016,y+dy,.096),(x+t+.016,y+dy,.096)],gold,.003)
    icon(x,y,.105)

def area(name,loc,color,power,size,target):
    bpy.ops.object.light_add(type="AREA",location=loc)
    o=bpy.context.object;o.name=name;o.data.energy=power;o.data.color=color;o.data.shape="DISK";o.data.size=size
    o.rotation_euler=(Vector(target)-o.location).to_track_quat("-Z","Y").to_euler()
area("Warm softbox",(-2,2,5),(1,.70,.45),550,4,(0,0,0))
area("Lilac rim",(2,-1,3),(.48,.35,1),320,3,(0,0,0))
area("Mint fill",(-1,-2,3),(.35,1,.85),180,3,(0,0,0))
bpy.ops.object.camera_add(location=(0,0,8),rotation=(0,0,0))
cam=bpy.context.object;cam.data.type="ORTHO";cam.data.ortho_scale=3.0;scene.camera=cam
scene.render.filepath=os.path.join(out,"karasoka-table-atlas.png")
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out,"karasoka-table.blend"))
bpy.ops.render.render(write_still=True)
