import sys,struct
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sc4dis import img,B
def xrefs(v):
    b=struct.pack('<I',v); r=[];i=0
    while True:
        i=img.find(b,i)
        if i<0:break
        r.append(B+i); i+=1
    return r
if __name__=='__main__':
    for a in sys.argv[1:]:
        print(a,[hex(x) for x in xrefs(int(a,16))])
