import hole,glob,sys
O='/mnt/Giochi/AmigaShare/prova_confronto/livello4_'
L=[(n,O+n+'.wav') for n in('1_come_adesso','2_accordi_giusti','4_arrangiato_75KB')]+[(q,f'{q}_24/m24.wav') for q in sys.argv[1:]]
for n,p in L: h=hole.score('24',p); print(f'{n:20s} buchi {h[0]:.2f}  bande',' '.join('%.1f'%v for v in h[1]),' vuoti',h[2])
