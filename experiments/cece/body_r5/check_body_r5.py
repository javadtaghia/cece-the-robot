"""Overlap and access checks for Cece body R5. Usage: python check_body_r5.py <source STLs> <R16 STLs>"""
import json, itertools, re
from build_body_r5 import *
R16 = sys.argv[2]
inter = lambda a,b: float(trimesh.boolean.intersection([a,b],engine='manifold').volume)
def hits(m, env, tol=.05): return {n:round(v,2) for n,e in env.items() if (v:=inter(m,e))>tol}
def servo(s, dz=0):      # full SG90 with ears, cable stub, 0.0 = seated on the posts at Z=-32
    z=-36.3+dz; x=25.5*s
    return U(bx(x-6.1,x+6.1,-16.9,5.9,z,z+22.7),bx(x-6.1,x+6.1,-21.6,10.6,z+4.3,z+6.8),cyl(11.8,(x,0,z-4),(x,0,z+1)),cyl(4.0,(x,0,z-7),(x,0,z-3)))
DYc=DY
comp = {
 'battery 52x31x12': bx(-15.5,15.5,-25.3,26.7,-36.8,-24.8),
 'hip motor +X': servo(1), 'hip motor -X': servo(-1),
}
comp['regulator 50x17x10']=bx(-17.6,-.6,-24.6,25.4,-18.1,-8.1)
comp['ring (estimate + room)']=bx(0,RING[0],-22.2,-22.2+RING[1],-18.1,-18.1+RING[2])
comp['capacitor (estimate + room)']=bx(-CAP[1]/2,CAP[1]/2,-20.6,-20.6+CAP[0],.1,.1+CAP[2])
comp['switch board']=U(bx(SX-7.6,SX+7.6,28.15,29.17,-20.9,-3.1),bx(SX-3,SX+3,29.1,31.07,-20.9,-16.9),bx(SX-6,SX+6,29.1,30.6,-16.9,-3.1))
comp['driver board']=bx(-25,27,DYc-12.7,DYc+12.7,3.55,5.15)
comp['driver underside sockets']=U(bx(-15.4,-9,DYc-4.9,DYc+4.9,2.1,3.55),bx(12.8,18,DYc-2.5,DYc+2.5,2.1,3.55))
comp['motor plugs']=bx(-3.8,5.8,DYc-9.3,DYc+9.3,5.2,21.6)
comp['motor plug wire bend']=bx(-3.8,5.8,DYc-9.3,DYc+9.3,21.6,32)
comp['amplifier 18x18']=bx(-24.7,-6.7,11.6,29.6,10.25,12)
comp['small parts board + 1N5819, JP1']=bx(6.7,24.7,11.6,29.6,10.25,16)
comp['sensor board']=bx(-22.5,22.5,-28,-26.4,4.5,24.5)
comp['sensor cans']=U(*[cyl(16,(13*s,-40,14.5),(13*s,-28,14.5)) for s in S2])
comp['sensor back chips']=bx(-19,19,-26.4,-23.9,5,24)
# boards with 2.54 mm headers, 14 mm jumper plugs and room for the wire to turn
pl=lambda *b: bx(*b)
comp['switch pin rows + plugs']=U(*[bx(*sorted((SX+5.05*s,SX+7.6*s)),6,28.1,-20.9,-3.1) for s in S2])
comp['amplifier pin rows + plugs']=U(bx(-24.7,-22.1,11.6,29.6,12,32),bx(-9.3,-6.7,11.6,29.6,12,32))
comp['small parts pins + plugs']=bx(8,24,11.6,29.6,16,32)
comp['driver end pins + plugs']=U(bx(-24.9,-22.4,DY-5.2,DY+5.2,5.2,28),bx(12.8,18,DY-5.2,DY+5.2,5.2,28))
comp['sensor pins + plugs']=bx(-5.2,5.2,-29,-25.3,-16,4.4)
comp['ESP32 pin rows + plugs']=U(bx(-8,14,-14.8,7,33,35.6),bx(-8,14,-14.8,7,48.4,51))
comp['speaker 28x5']=cyl(28,(0,32.3,17),(0,37.3,17),96)
comp['screen board']=D(bx(-23.5,23.5,-40.12,-38.54,-36.78,-1.22),*[cyl(2.4,(x,-45,z),(x,-30,z)) for x,z in HO]); comp['screen glass']=bx(-18,18.5,-41.22,-40.12,-35.77,-1.97)
comp['screen plug, short']=bx(18.5,23.5,-34.5,-23,-28.7,-6.7)
comp['screen screws']=U(*[cyl(3.8,(x,-41.7,z),(x,-40.13,z)) for x,z in HO])
for f,n in (('ESP_Side_Bridge','R16 holder'),('ESP_Stack_Envelope','ESP32 + camera'),('USB_Plug_Clearance_Provisional','USB plug at ESP32')): comp[n]=trimesh.load(f'{R16}/{f}.stl')
# cable corridors (space that must stay open), sized for a servo plug 8 x 3 or a bundle
for s in S2:
    comp[f'ankle lead riser {s}']=bx(*sorted((22.7*s,28*s)),17.2,23.6,-31,-14)
    comp[f'motor leads through shelf {s}']=bx(*sorted((17.8*s,25.5*s)),-18,-9.8,-13,3)
    comp[f'side cable channel {s}']=bx(*sorted(((22.9 if s>0 else 19.5)*s,31*s)),-9,17,-13,-4)
comp['rear cable opening']=bx(-6.3,5.9,25.8,30.5,-20.5,3)
comp['battery cable room, back 7 mm']=bx(-13,13,26.7,33.7,-35.2,-24.8)
comp['battery cable room, front 5 mm']=bx(-12,12,-30.9,-25.3,-36.4,-24.8)
comp['front cable turns up']=bx(-12,12,-31,-25.3,-24.8,-16.2)
comp['cable room above regulator and ring']=bx(-17,17,-20,-3,-6.9,-2.6)
comp['front cable folded over battery']=bx(-11,-3,-31,25,-24.75,-21.2)
others={n:src(n) for n in ('Left_Leg','Right_Leg','Left_Foot','Right_Foot','Left_Arm','Right_Arm','Antenna')}
rep={}
P={**parts,**others}
if __name__=='__main__':
    rep['printed_vs_printed']={f'{a} / {b}':v for (a,x),(b,y) in itertools.combinations(P.items(),2) if (v:=round(inter(x,y),2))>.05}
    base={f'{a} / {b}':v for (a,x),(b,y) in itertools.combinations({**others,'Body':src('Body'),'Head':src('Rounded_Head_Study'),'Frame':src('Heart_Frame_V3'),'Cover':src('Rear_Cover_Study')}.items(),2) if (v:=round(inter(x,y),2))>.05}
    rep['same_check_on_old_model']=base
    rep['part_vs_printed']={n:h for n,m in comp.items() if (h:=hits(m,P))}
    rep['part_vs_OLD_printed']={n:h for n,m in comp.items() if (h:=hits(m,{'Head':src('Rounded_Head_Study'),'Leg':others['Right_Leg'],'LegL':others['Left_Leg']}))}
    rep['part_vs_part']={f'{a} / {b}':v for (a,x),(b,y) in itertools.combinations(comp.items(),2) if (v:=round(inter(x,y),2))>.05}
    B0={k:v for k,v in {'body':parts['Cece_Body_R5'],'battery':comp['battery 52x31x12'],'screen plug':comp['screen plug, short'],'switch':comp['switch board'],'tray':parts['Cece_Power_Tray_R5'],'regulator':comp['regulator 50x17x10'],'ring':comp['ring (estimate + room)']}.items()}
    rep['motor_straight_drop']={str(s):{dz:h for dz in np.arange(0,42,1.) if (h:=hits(servo(s,dz),B0))} for s in S2}
    b=U(comp['battery 52x31x12'],comp['battery cable room, front 5 mm'],bx(-11,-3,-31,30,-24.9,-21.2))   # with a flat cable folded back on top; h={}
    for dy in range(0,64,2):
        m=b.copy(); m.apply_translation((0,dy,0)); q=hits(m,{'body':parts['Cece_Body_R5'],'tray':parts['Cece_Power_Tray_R5'],'legs':others['Left_Leg'],'feet':others['Left_Foot']})
        if q: h[dy]=q
    rep['battery_slides_out_the_back']=h
    h={}
    load=U(parts['Cece_Shelf_R5'],*[comp[k] for k in ('capacitor (estimate + room)','amplifier 18x18')])
    for dz in range(0,20,1):
        m=load.copy(); m.apply_translation((0,0,dz)); q=hits(m,{'body':parts['Cece_Body_R5'],'plug':comp['screen plug, short'],'tray':parts['Cece_Power_Tray_R5'],'regulator':comp['regulator 50x17x10'],'ring':comp['ring (estimate + room)'],'switch':comp['switch board'],'switch plugs':comp['switch pin rows + plugs']})
        if q: h[dz]=q
    rep['loaded_shelf_lifts_out']=h
    H=U(parts['Cece_Head_R5'],parts['Cece_Sensor_Bar_R5'],parts['Cece_Rear_Cover_R5'],parts['Cece_Speaker_Clip_R5'],comp['R16 holder'],comp['sensor board'],comp['sensor pins + plugs'],comp['sensor back chips'],comp['ESP32 pin rows + plugs'])
    L=U(parts['Cece_Shelf_R5'],parts['Cece_Body_R5'],*[comp[k] for k in ('driver board','motor plugs','motor plug wire bend','amplifier 18x18','small parts board + 1N5819, JP1','amplifier pin rows + plugs','small parts pins + plugs','driver end pins + plugs','capacitor (estimate + room)')]); h={}
    for dz in range(0,60,3):
        m=H.copy(); m.apply_translation((0,0,dz))
        if (v:=inter(m,L))>.05: h[dz]=round(v,2)
    rep['closed_head_lifts_off']=h
    h={}
    for i in range(0,22):   # shelf out: tip the wired switch board off its lip, then lift; modelled as lift 2.2 then pull in
        m=U(comp['switch board'],comp['switch pin rows + plugs']); m.apply_translation((0,-max(0,i-3)*.8,min(i,3)*.75))
        if (v:=inter(m,parts['Cece_Body_R5']))>.05: h[i]=round(v,2)
    rep['wired_switch_comes_out']=h
    h={}; load=U(parts['Cece_Power_Tray_R5'],comp['regulator 50x17x10'],comp['ring (estimate + room)'])
    for dz in range(0,24):
        m=load.copy(); m.apply_translation((0,0,dz)); q=hits(m,{'body':parts['Cece_Body_R5'],'motors':U(comp['hip motor +X'],comp['hip motor -X']),'switch plugs':comp['switch pin rows + plugs'],'screen plug':comp['screen plug, short']})
        if q: h[dz]=q
    rep['loaded_power_tray_lifts_out']=h
    tools={}
    env={k:v for k,v in {**P,**comp}.items()}
    for s in S2:
        for y in (8.7,-19.5): tools[f'driver to motor screw {s},{y}']=hits(cyl(4,(25.5*s,y,-27),(25.5*s,y,60)),{'body':parts['Cece_Body_R5'],'plug':comp['screen plug, short']})
        for t in S2: tools[f'driver to shelf screw {s},{t}']=hits(cyl(4,(27*s,29.8*t,.1),(27*s,29.8*t,60)),{'body':parts['Cece_Body_R5'],'shelf':parts['Cece_Shelf_R5'],'amp':comp['amplifier 18x18']})
    rep['tool_access_blocked']={k:v for k,v in tools.items() if v}
    rep['weights_g_solid_PLA']={n:round(m.volume*1.24e-3,1) for n,m in parts.items()}
    rep['assumed']={'ring_reserved':RING,'capacitor_reserved':CAP,'note':'cables are reserved corridors, not modelled wires; geometry only, not a physical fit or strength test'}
    [m.export(os.path.join(sys.argv[3],'c_%02d_%s.stl'%(i,re.sub('[^A-Za-z0-9]+','_',n)))) for i,(n,m) in enumerate(comp.items())] if len(sys.argv)>3 else None
    json.dump(rep,open(os.path.join(OUT,'body_r5_checks.json'),'w'),indent=1,default=str); print('\n'.join(f'{k}: {v}' for k,v in rep.items()))
