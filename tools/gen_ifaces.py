import re,sys
G=sys.argv[1]
def block(fname, cls):
    t=open(f"{G}/{fname}",encoding='utf-8-sig').read()
    t=re.sub(r'/\*.*?\*/','',t,flags=re.S)
    t=re.sub(r'//[^\n]*','',t)
    m=re.search(r'class\s+'+cls+r'\b[^;{]*\{',t)
    i=m.start(); depth=0; j=m.end()-1
    while True:
        c=t[j]
        if c=='{': depth+=1
        elif c=='}':
            depth-=1
            if depth==0: break
        j+=1
    body=t[i:j+1]+';'
    body='\n'.join(l.rstrip() for l in body.splitlines() if l.strip())
    return body
out=['// Generated from gzcom-dll headers (LGPL 2.1) by tools/gen_ifaces.py.',
 '// Only the vtable order matters; STL/SC4 container parameter types are opaque placeholders.',
 '#pragma once','#include "sc4_types.h"','']
for f,c in [('cIGZUnknown.h','cIGZUnknown'),('cIGZString.h','cIGZString'),('cIGZCOM.h','cIGZCOM'),
            ('cIGZFrameWork.h','cIGZFrameWork'),('cIGZCOMDirector.h','cIGZCOMDirector'),
            ('cIGZFrameWorkHooks.h','cIGZFrameWorkHooks'),('cISC4App.h','cISC4App'),('cISC4City.h','cISC4City'),
            ('cISC4Occupant.h','cISC4Occupant'),('cISC4OccupantFilter.h','cISC4OccupantFilter'),
            ('cISC4OccupantManager.h','cISC4OccupantManager'),('cISC4PropOccupant.h','cISC4PropOccupant'),('cIGZBuffer.h','cIGZBuffer'),('cIGZMessage2.h','cIGZMessage2'),('cIGZMessage2Standard.h','cIGZMessage2Standard'),('cIGZMessageTarget2.h','cIGZMessageTarget2'),('cIGZMessageServer2.h','cIGZMessageServer2'),('cIGZCheatCodeManager.h','cIGZCheatCodeManager'),('cIGZSystemService.h','cIGZSystemService'),('cISC4Region.h','cISC4Region'),('cISC4RegionalCity.h','cISC4RegionalCity'),('cISC4Simulator.h','cISC4Simulator'),('cIGZWinMessageFilter.h','cIGZWinMessageFilter')]:
    out.append(block(f,c))
    out.append('')
names=[c for _,c in [l.split('|') for l in []]]
txt='\n'.join(out)
defs=re.findall(r'^class (\w+)',txt,flags=re.M)
txt=txt.replace('#include "sc4_types.h"\n','#include "sc4_types.h"\n\n'+''.join(f'class {d};\n' for d in defs),1)
open(sys.argv[2],'w').write(txt)
