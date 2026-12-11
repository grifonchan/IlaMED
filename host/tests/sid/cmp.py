import sys
a=open(sys.argv[1],'rb').read(); b=open(sys.argv[2],'rb').read()
n=min(len(a),len(b))//50
A=[a[i*50:i*50+25] for i in range(n)]; B=[b[i*50:i*50+25] for i in range(n)]
def score(off, regs=range(25)):
    m=t=0
    for i in range(max(0,-off), min(n, n-off)):
        x=A[i]; y=B[i+off]
        t+=1; m+= all(x[r]==y[r] for r in regs)
    return m/max(t,1)
best=max(range(-60,61), key=lambda o: score(o))
ctrl=[4,11,18]
print(f"offset {best} steps: all regs {score(best):.3f}, ctrl {score(best,ctrl):.3f}, freq {score(best,[0,1,7,8,14,15]):.3f}")
print(' '.join(f"{r:02X}:{score(best,[r]):.2f}" for r in range(25)))
if len(sys.argv)>3:
    for i in range(200,206):
        print(A[i].hex(), B[i+best].hex())
