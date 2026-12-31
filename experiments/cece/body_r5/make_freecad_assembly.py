# Run with freecadcmd. Collects the R5 STLs, unchanged Cece parts and part-space shapes into one viewable assembly.
import FreeCAD, Mesh, glob, os
SP = os.environ['CECE_R5_WORK']; OUT = os.environ['CECE_R5_OUT']
d = FreeCAD.newDocument('Cece_Body_R5_Assembly')
def grp(name, files, strip=0):
    g = d.addObject('App::DocumentObjectGroup', name)
    for f in files:
        n = os.path.basename(f)[strip:-4]; o = d.addObject('Mesh::Feature', n); o.Mesh = Mesh.Mesh(f); o.Label = n; g.addObject(o)
grp('New_printed_parts_R5', sorted(glob.glob(OUT + '/*.stl')))
grp('Unchanged_printed_parts', [SP + '/m/%s.stl' % n for n in ('Left_Leg','Right_Leg','Left_Foot','Right_Foot','Left_Washer','Right_Washer','Left_Arm','Right_Arm','Antenna')])
grp('Parts_and_cable_space', sorted(glob.glob(SP + '/c5/*.stl')), 5)
d.saveAs(OUT + '/Cece_Body_R5_Assembly.FCStd'); print('OBJECTS', len(d.Objects))
