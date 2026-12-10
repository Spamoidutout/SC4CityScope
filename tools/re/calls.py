import sys,struct
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sc4dis import img,B
def callers(t,lo=0x407000,hi=0xa80000):
    r=[]
    for i in range(lo-B,hi-B-5):
        if img[i] in (0xe8,0xe9) and struct.unpack_from('<i',img,i+1)[0]+B+i+5==t: r.append(B+i)
    return r
if __name__=='__main__':
    for a in sys.argv[1:]:
        print(a,[hex(x) for x in callers(int(a,16))])
