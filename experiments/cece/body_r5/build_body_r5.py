"""Cece body R5: new inside layout, same outside size. Units mm, assembly axes.
Usage: python build_body_r5.py <folder of STLs exported from the current assembly>
Needs trimesh, manifold3d, shapely. Source files are only read."""
import sys, os, json
import numpy as np, trimesh, shapely
from trimesh.creation import box as _b, cylinder as _c, extrude_polygon
SRC = sys.argv[1]; OUT = os.path.dirname(os.path.abspath(__file__))
src = lambda n: trimesh.load(os.path.join(SRC, n + '.stl'))
def bx(x0,x1,y0,y1,z0,z1): return _b(bounds=[[x0,y0,z0],[x1,y1,z1]])
def cyl(d, a, b, n=48): return _c(radius=d/2, segment=[a, b], sections=n)
U = lambda *m: trimesh.boolean.union(m, engine='manifold')
D = lambda a, *m: trimesh.boolean.difference([a, *m], engine='manifold')
def hull(*m): return trimesh.util.concatenate(m).convex_hull
S2 = (1, -1)

# ---- assumed sizes: change these two when the real parts are measured ----
RING = (17.6, 22, 11)      # space reserved: ring with wire wound on it
CAP = (12, 23, 11)       # space reserved: 1000 uF capacitor
SCREW = 1.7              # pilot for M2 screws in PLA

# ---- body ----
body = src('Body')
cut = [bx(-30,30,34.52,60,-60,-14)]                       # old charger posts
cut += [bx(-16.5,16.5,30,36,-36.95,-22.8)]                # battery door opening
cut += [bx(-16.2,16.2,-27.2,33,-36.95,-31)]               # clear old bumps on the battery floor
for s in S2:
    cut += [cyl(12.6,(25.5*s,0,-40),(25.5*s,0,-34.5)),    # looser motor nose hole
            bx(25.5*s-5,25.5*s+5,-17.4,6.6,-36.9,-29)]    # looser motor pocket
body = D(body, *cut)
add = [bx(-9,9,32.4,34.5,-22.8,-17)]                      # close top of old charger hole
for s in S2:
    add += [bx(*sorted((16.6*s,18.6*s)),-20,14,-36.8,-22.9), bx(*sorted((15.2*s,16.7*s)),-20,14,-24.1,-22.9)]  # battery rails
    add += [bx(*sorted((17.4*s,23.6*s)),27.5,32.7,-36.9,-26.3)]                          # door screw bosses
    for t in S2:                                                                         # shelf bosses
        a=bx(*sorted((24*s,30.2*s)),*sorted((27*t,32.7*t)),-10,-2.4); w=bx(*sorted((24*s,28.2*s)),*sorted((32.5*t,32.7*t)),-17,-16)
        add.append(hull(a,w))
for s in S2: add += [bx(*sorted((16.6*s,18.6*s)),y0,y1,-23,-20.1) for y0,y1 in ((-20,-17.2),(-8.8,0.8),(9.2,14))]   # raised rail tops with notches for the power tray
add += [bx(*sorted((12.2*s,16.8*s)),-27.4,-25.4,-37.6,-26.5) for s in S2] + [bx(-12.6,12.6,-32.6,-31.1,-37.6,-27)]  # corner stops, cable gap, fence before screen
#                                                # battery front stop
add += [bx(17.2,26,-34.5,-32.5,-37.5,-31), bx(17.2,26,-34.5,-32.5,-5.9,-0.5)]           # wall behind screen corners
HO = [(x,z) for x in (20.95,-20.95) for z in (-3.76,-34.24)]
add += [cyl(4.4,(x,-33,z),(x,-38.5,z)) for x,z in HO]                                    # screen standoffs
add += [bx(*sorted((26.5*s,28.6*s)),-39,-34.3,-13.5,-7.5) for s in S2]                   # heart frame ears
SX=15.0                                                                                   # power switch pocket
for s in S2: add.append(bx(*sorted((SX+7.85*s,SX+8.9*s)),28.0,32.7,-22.5,-3.0))           # side guides stop at the board's back face
add.append(bx(SX-8.9,SX+8.9,28.0,32.7,-22.5,-21.1))                                       # ledge under the board
add.append(bx(SX-4.6,SX+4.6,26.4,28.2,-22.5,-19.4))                                       # lip behind the board, between the pin rows
add.append(bx(SX-4.6,SX+4.6,31.1,32.7,-5.2,-3.0))                                         # rest on the wall side
body = U(body, *add)
cut = [cyl(SCREW,(20.5*s,27.9,-29.5),(20.5*s,36,-29.5)) for s in S2]
cut += [cyl(SCREW,(27*s,29.8*t,-9.5),(27*s,29.8*t,0)) for s in S2 for t in S2]
cut += [cyl(SCREW,(x,-39,z),(x,-33,z)) for x,z in HO]
cut += [cyl(2.3,(25*s,-36.8,-10.5),(30*s,-36.8,-10.5)) for s in S2]
cut += [bx(SX-7.85,SX+7.85,28.0,29.4,-21.1,-5.3)]
cut += [cyl(4.2,(SX,31,-18.9),(SX,36,-18.9))]                                            # button hole
cut += [bx(17.7,24.2,-42,-16.7,-29.45,-5.95)]                                            # keep screen cable route
cut += [bx(-16,3,32,36,-23,-19.3)]                                                        # extra height so a front cable can lie over the battery
cut += [bx(-16.5,16.5,30,36,-36.95,-22.8), cyl(7.4,(SX,29.3,-18.9),(SX,32.5,-18.9))]
oct_ = shapely.Polygon([(32.5,-28.7),(32.5,28.7),(28.7,32.5),(-28.7,32.5),(-32.5,28.7),(-32.5,-28.7),(-28.7,-32.5),(28.7,-32.5)]).buffer(-.4)
relief = extrude_polygon(oct_.buffer(.15), 3); relief.apply_translation((0,0,-2.45)); cut.append(relief)  # shelf seat
body = D(body, *cut)
# ---- shelf ----
B = shapely.box
p = B(-26,-31,26,32).union(B(-31,26.6,31,33)).union(B(-31,-33,31,-26.6)).intersection(oct_)
p = p.difference(B(17,-19,40,-8.8)).difference(B(-40,-19,-17,-8.8)).difference(B(-7,23.5,7,40)).difference(B(SX-7,30.5,SX+7,40))
p = p.difference(B(-8,-33,8,-24.8))   # sensor plugs hang through here
p = p.difference(B(16.5,-33,23.7,-26))                                                    # screen cable rises here
slot = lambda x,y,w=3.4,h=1.8: B(x-w/2,y-h/2,x+w/2,y+h/2)
for s in S2:
    for t in S2: p = p.difference(shapely.Point(27*s,29.8*t).buffer(1.2))
shelf = extrude_polygon(p, 2.4); shelf.apply_translation((0,0,-2.4))
DY=5.5; DH=[(x,DY+q) for x in (-22.05,24.0) for q in (-9.7,9.7)]
PEG=[(9.5,3.0),(15.6,-24.8),(-13,28)]                                                     # pegs that hold the power tray down
tabs=[cyl(5,(x,y,-18.1),(x,y,-1)) for x,y in PEG]
tabs+=[bx(SX-4.6,SX+4.6,26.4,27.9,-6.2,-1)]                                                # finger that keeps the switch in place
for s in S2:                                                                              # raised trays, boards lie flat with pins up
    tabs+=[bx(*sorted((6.9*s,24.6*s)),11.6,29.6,8.2,10.2), bx(*sorted((6.9*s,24.6*s)),19.0,21.0,-.5,9), bx(*sorted((8*s,10*s)),19.0,29.6,-.5,9)]
shelf = U(shelf,*tabs,*[cyl(5.4,(x,y,-.5),(x,y,3.5)) for x,y in DH])
cut=[cyl(SCREW+.2,(x,y,-3),(x,y,4)) for x,y in DH]+[cyl(4.6,(x,DY+9.7,7),(x,DY+9.7,12)) for x in (-22.05,24.0)]
for s in S2:
    for x in (10,15.7,21.4):
        for y in (13.4,27.8): cut.append(bx(x*s-1.7,x*s+1.7,y-.9,y+.9,7,12))
for x in (-10,-5,5,10): cut.append(bx(x-1.7,x+1.7,-9.6,-7.8,-3,1)); cut.append(bx(x-1.7,x+1.7,-22.6,-20.8,-3,1))   # capacitor ties
shelf = D(shelf,*cut)
# ---- power tray: regulator and ring sit above the battery ----
q = B(-18.4,-25,0,30.3).union(B(-1,-25,18.4,0.6)).union(B(-1,-1,12.2,5.4)).union(B(15.4,-1,18.4,8.8)).union(B(13,-27,18.2,-20)).difference(B(-6.5,25.8,1,31))
for y in (-20,-8,8,21): q = q.difference(slot(-17.0,y,1.6,3.4)).difference(slot(-1.0,y,1.6,3.4))
for y in (-18,-11,-4): q = q.difference(slot(16.4,y,1.6,3.4)).difference(slot(1.4,y,1.6,3.4))
tray = extrude_polygon(q, 1.8); tray.apply_translation((0,0,-20.0))
tray = U(tray,*[bx(*sorted((16.8*s,18.4*s)),y,y+7.6,-22.7,-19) for s in S2 for y in (-16.8,1.2)])
# ---- door, button, sensor bar ----
door = U(bx(-24.4,24.4,34.6,36.6,-37.4,-21.6), bx(-16.1,16.1,33,34.8,-36.2,-23.2))
door = U(door, bx(-24.4,6,34.6,36.6,-21.8,-17.9))
door = U(door,*[bx(*sorted((13.7*s,16.0*s)),27.0,34.8,-36.2,-27) for s in S2])  # fingers touch battery corners, not cables
door = D(door,*[cyl(2.4,(20.5*s,30,-29.5),(20.5*s,40,-29.5)) for s in S2],bx(-13.5,13.5,32,34.6,-35.4,-24))
button = U(cyl(6.6,(SX,31.3,-18.9),(SX,32.3,-18.9)), cyl(3.6,(SX,31.5,-18.9),(SX,35.9,-18.9)))
bar = U(bx(-30,30,-23.4,-20.9,11,18),*[bx(*sorted((20*s,22.3*s)),-26.35,-23,11.5,17.5) for s in S2])
bar = D(bar,*[cyl(2.4,(27*s,-30,14.5),(27*s,-10,14.5)) for s in S2])
# ---- head (sensor posts) ----
head = src('Rounded_Head_Study')
head = U(head,*[bx(*sorted((24*s,30*s)),-39,-23.4,11,18) for s in S2])
head = D(head,*[cyl(SCREW,(27*s,-32.5,14.5),(27*s,-20,14.5)) for s in S2])
# ---- rear cover (speaker cup) ----
cover = src('Rear_Cover_Study'); C=(0,17)
ring = D(cyl(31.8,(0,31.9,17),(0,37.6,17),96),cyl(28.6,(0,30,17),(0,37.4,17),96),bx(-20,-12,30,36.4,14,20))
lip = trimesh.boolean.intersection([D(cyl(31.8,(0,30.9,17),(0,32,17),96),cyl(25.2,(0,30,17),(0,33,17),96)),bx(-20,20,30,33,0,7)],engine='manifold')
cover = U(cover,ring,lip,*[cyl(5,(13.6*s,31.9,31),(13.6*s,37.6,31)) for s in S2])
grille=[cyl(2.6,(x,30,z),(x,40,z),24) for x in (-10,-5,0,5,10) for z in (7,12,17,22,27) if (x**2+(z-17)**2)<125]
cover = D(cover,*[cyl(SCREW,(13.6*s,31,31),(13.6*s,37.2,31)) for s in S2],*grille)
clip = D(bx(-16.4,16.4,29.9,31.9,27.3,33.8),*[cyl(2.4,(13.6*s,29,31),(13.6*s,33,31)) for s in S2])
# ---- heart frame ----
frame = D(src('Heart_Frame_V3'),*[cyl(SCREW,(23*s,-36.8,-10.5),(27*s,-36.8,-10.5)) for s in S2])
parts = dict(Cece_Body_R5=body,Cece_Shelf_R5=shelf,Cece_Power_Tray_R5=tray,Cece_Battery_Door_R5=door,Cece_Power_Button_R5=button,Cece_Sensor_Bar_R5=bar,
             Cece_Head_R5=head,Cece_Rear_Cover_R5=cover,Cece_Speaker_Clip_R5=clip,Cece_Heart_Frame_R5=frame)
if __name__=='__main__':
    for n,m in parts.items():
        m.export(os.path.join(OUT,n+'.stl')); print(n,'solid' if m.is_volume else 'NOT SOLID','pieces',len(m.split()),'vol',round(m.volume),m.bounds.round(1).tolist())
