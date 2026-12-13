// Picks the sounds (mixes of 1-4 notes, transposable) and places every note in 4 columns.
// in: N; per note: ch row trow t0 t1 tnext semi patch lvl wa ws home   (t in s; sorted by row) ; NP; per patch: bytes single, bytes in a mix, span single
// args: budget spanmix nthreads fixedbeam
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <map>
#include <set>
#include <unordered_map>
#include <algorithm>
#include <thread>
#include <atomic>
#include <string>
#include <cstring>
#include <cstdint>
#include <array>
using namespace std;
struct Note{int ch,row;double t0,t1;int semi,patch,lvl;double wa,ws;int home,drum;};
struct Patch{double b1,bm;int sp;};
vector<Note> N; vector<Patch> P; vector<vector<int>> R; int spm; 
typedef uint64_t u64;
struct Key{u64 k;int root;};
static Key key(const int*id,const int*age,int n){          // canonical: sorted (semi-root,patch,level step,age)
    int root=999,top=999; for(int i=0;i<n;i++){root=min(root,N[id[i]].semi);top=min(top,N[id[i]].lvl);}
    unsigned v[8]; for(int i=0;i<n;i++){const Note&x=N[id[i]];int l=n==1?0:min(3,(x.lvl-top+4)/8); v[i]=((x.semi-root)<<9)|(x.patch<<4)|(l<<1)|age[i];}
    sort(v,v+n); u64 h=1469598103934665603ull; for(int i=0;i<n;i++){h^=v[i]+0x9e3779b9u;h*=1099511628211ull;h^=h>>29;} return {h*8+n,root};
}
struct Cand{u64 k;int hi,sp;double cost;double val;int n;};
struct Set{unordered_map<u64,vector<pair<int,int>>> m; void add(const Cand&c){m[c.k].push_back({c.hi,c.sp});} bool has(const Key&q)const{auto i=m.find(q.k); if(i==m.end())return false; for(auto&w:i->second) if(q.root<=w.first&&q.root>=w.first-w.second) return true; return false;}};
struct Col{int n;int id[4];double st[4];};                  // notes sounding, since when each one has been heard
struct St{Col c[4];double s;int par;int ev[4][5];};         // ev: n, ids placed in this row (n=-1: untouched)
static double sus(const Note&x,double a,double b){ b=min(b,x.t1); if(b<=a)return 0; return x.ws*(exp(-(a-x.t0)/.45)-exp(-(b-x.t0)/.45)); }
double run(const Set&S,int B,vector<vector<array<int,5>>>*out){
    vector<St> cur(1),nx; memset(&cur[0],0,sizeof(St)); vector<vector<St>> hist;
    for(auto&r:R){ double t=N[r[0]].t0; int m=min<int>(r.size(),9);
        // chunks of new notes only, that exist
        vector<int> ch; for(int b=1;b<1<<m;b++){int k=__builtin_popcount(b); if(k>4)continue; int id[4],ag[4]={0},q=0; for(int i=0;i<m;i++) if(b>>i&1) id[q++]=r[i]; if(S.has(key(id,ag,k))) ch.push_back(b);}
        struct T{St s;int used;}; vector<T> a,b; for(size_t i=0;i<cur.size();i++){T x{cur[i],0}; x.s.par=i; for(int q=0;q<4;q++)x.s.ev[q][0]=-1; a.push_back(x);}
        for(int q=0;q<4;q++){ b.clear();
            for(auto&x:a){ b.push_back(x);                  // leave it alone
                Col&c=x.s.c[q]; int al[4],an=0; for(int i=0;i<c.n;i++) if(N[c.id[i]].t1>t+.03) al[an++]=i;
                for(int bb:ch) if(!(bb&x.used)){ int id[8],ag[8],n=0; for(int i=0;i<m;i++) if(bb>>i&1){id[n]=r[i];ag[n++]=0;}
                    double g=0; bool no=false; for(int i=0;i<n;i++){const Note&z=N[id[i]]; if(!(z.drum>>(1+q)&1)) no=true; g+=z.wa-(z.home!=q?.06*z.wa:0);}
                    if(no) continue;
                    int lk=0; for(int i=0;i<an;i++){const Note&z=N[c.id[al[i]]]; if((z.drum&1)&&z.t1-t>max(.05,.18*(z.t1-z.t0))) lk|=1<<i;}
                    auto put=[&](int keep){ if(lk&~keep) return; T y=x; Col&d=y.s.c[q]; double l=0; for(int i=0;i<c.n;i++) l+=sus(N[c.id[i]],c.st[i],t);   // what the old sound was worth up to here
                        int o=0; y.s.s+=g+l; d.n=0; for(int i=0;i<n;i++){d.id[d.n]=id[i];d.st[d.n++]=t;} y.s.ev[q][0]=0; for(int i=0;i<n;i++) y.s.ev[q][++o]=id[i];
                        for(int i=0;i<an;i++) if(keep>>i&1){ d.id[d.n]=c.id[al[i]];d.st[d.n++]=t; y.s.ev[q][++o]=c.id[al[i]]; }
                        y.s.ev[q][0]=o; y.used|=bb; b.push_back(y); };
                    put(0);
                    for(int k=1;k<1<<an;k++) if(n+__builtin_popcount(k)<=4){ int n2=n; for(int i=0;i<an;i++) if(k>>i&1){id[n2]=c.id[al[i]];ag[n2++]=1;} if(S.has(key(id,ag,n2))) put(k); }
                } }
            auto val=[&](const T&x){double s=x.s.s; for(int z=0;z<4;z++) for(int i=0;i<x.s.c[z].n;i++) s+=sus(N[x.s.c[z].id[i]],x.s.c[z].st[i],t+.35); return s;};
            if((int)b.size()>B){ vector<pair<double,int>> o; for(size_t i=0;i<b.size();i++)o.push_back({-val(b[i]),(int)i}); nth_element(o.begin(),o.begin()+B,o.end()); vector<T> c; for(int i=0;i<B;i++)c.push_back(b[o[i].second]); a.swap(c);} else a.swap(b);
        }
        nx.clear(); for(auto&x:a) nx.push_back(x.s); cur.swap(nx); if(out) hist.push_back(cur);
    }
    double best=-1;int bi=0; for(size_t i=0;i<cur.size();i++){double s=cur[i].s; for(int z=0;z<4;z++)for(int k=0;k<cur[i].c[z].n;k++) s+=sus(N[cur[i].c[z].id[k]],cur[i].c[z].st[k],1e9); if(s>best){best=s;bi=i;}}
    if(out){ out->assign(R.size(),{}); for(int r=R.size()-1;r>=0;r--){ St&x=hist[r][bi]; for(int q=0;q<4;q++) if(x.ev[q][0]>0){array<int,5> e; e[0]=q|x.ev[q][0]<<4; for(int i=0;i<4;i++)e[i+1]=i<x.ev[q][0]?x.ev[q][i+1]:-1; (*out)[r].push_back(e);} bi=x.par; } }
    return best;
}
int main(int c,char**v){
    double budget=atof(v[1]); spm=atoi(v[2]); int nt=atoi(v[3]),B=atoi(v[4]); int n; if(scanf("%d",&n)!=1)return 1; N.resize(n); for(auto&x:N) if(scanf("%d%d%lf%lf%d%d%d%lf%lf%d%d",&x.ch,&x.row,&x.t0,&x.t1,&x.semi,&x.patch,&x.lvl,&x.wa,&x.ws,&x.home,&x.drum)!=11)return 1;
    int np; if(scanf("%d",&np)!=1)return 1; P.resize(np); for(auto&p:P) if(scanf("%lf%lf%d",&p.b1,&p.bm,&p.sp)!=3)return 1;
    for(int i=0;i<n;i++){ if(R.empty()||N[R.back()[0]].row!=N[i].row) R.push_back({}); R.back().push_back(i);} 
    double tw=0; for(auto&x:N) tw+=x.wa+sus(x,x.t0,1e9);
    // candidates: new notes of a row together, and with notes still held
    struct Occ{double cost;int sp,n;map<int,double> r;}; unordered_map<u64,Occ> O;
    for(auto&r:R){ double t=N[r[0]].t0; vector<int> h; for(int i=0;i<r[0];i++) if(N[i].t1>t+.03&&N[i].t0>t-4) h.push_back(i); int m=min<int>(r.size(),9),hn=min<int>(h.size(),7);
        for(int b=1;b<1<<m;b++) for(int k=0;k<1<<hn;k++){ int a=__builtin_popcount(b),z=__builtin_popcount(k); if(a+z>4||z>2)continue; int id[4],ag[4],q=0; double w=0,cost=0;
            for(int i=0;i<m;i++)if(b>>i&1){id[q]=r[i];ag[q++]=0;} for(int i=0;i<hn;i++)if(k>>i&1){id[q]=h[h.size()-hn+i];ag[q++]=1;}
            for(int i=0;i<q;i++){const Note&x=N[id[i]]; w+=ag[i]?x.ws*.4:x.wa+x.ws*.6; cost=max(cost,q==1?P[x.patch].b1:P[x.patch].bm);}
            int mk=15; for(int i=0;i<q;i++) mk&=N[id[i]].drum>>1; if(!mk) continue;
            Key y=key(id,ag,q); auto&o=O[y.k]; o.cost=cost;o.n=q;o.sp=q==1?P[N[id[0]].patch].sp:spm; o.r[y.root]+=w; } }
    vector<Cand> C; for(auto&o:O){ vector<pair<double,int>> w; for(auto&x:o.second.r){double s=0; for(auto&y:o.second.r) if(y.first<=x.first&&y.first>=x.first-o.second.sp) s+=y.second; w.push_back({s,x.first});} sort(w.rbegin(),w.rend()); int k=0; for(auto&x:w){ if(k++>=3)break; C.push_back({o.first,x.second,o.second.sp,o.second.cost,x.first,o.second.n}); } }
    sort(C.begin(),C.end(),[](const Cand&a,const Cand&b){return a.val/a.cost>b.val/b.cost;}); fprintf(stderr,"possibili %zu, finestre %zu\n",O.size(),C.size()); if(C.size()>900) C.resize(900);
    Set S; double spent=0,now=0; vector<int> sel; vector<double> gain(C.size(),1e18); vector<char> in(C.size());
    auto evalall=[&](const vector<int>&js,vector<double>&res,int skip){ atomic<int> k{0}; res.assign(js.size(),0); vector<thread> th; for(int z=0;z<nt;z++)th.emplace_back([&]{int i; while((i=k++)<(int)js.size()){ Set s; for(int x:sel)if(x!=skip)s.add(C[x]); s.add(C[js[i]]); res[i]=run(s,B,0);} }); for(auto&x:th)x.join(); };
    auto grow=[&]{ for(;;){ // lazy greedy in batches
            vector<int> o; for(size_t i=0;i<C.size();i++) if(!in[i]&&spent+C[i].cost<=budget) o.push_back(i); if(o.empty())break;
            sort(o.begin(),o.end(),[&](int a,int b){return gain[a]/C[a].cost>gain[b]/C[b].cost;}); int bj=-1;double bg=0; vector<double> res;
            for(size_t p=0;p<o.size();p+=nt*4){ if(bj>=0&&gain[o[p]]/C[o[p]].cost<=bg)break; vector<int> js(o.begin()+p,o.begin()+min(o.size(),p+nt*4)); evalall(js,res,-1); for(size_t i=0;i<js.size();i++){double g=res[i]-now; gain[js[i]]=g; if(g/C[js[i]].cost>bg){bg=g/C[js[i]].cost;bj=js[i];}} }
            if(bj<0)break; in[bj]=1; sel.push_back(bj); spent+=C[bj].cost; now+=gain[bj]; Set s; for(int x:sel)s.add(C[x]); now=run(s,B,0); } };
    grow(); fprintf(stderr,"avido: %.3f con %zu suoni, %.0f byte\n",now/tw,sel.size(),spent);
    for(int it=0;it<atoi(v[5]);it++){ // swap: out with the least useful, in with the best
        vector<pair<double,int>> l; for(int x:sel){Set s; for(int y:sel)if(y!=x)s.add(C[y]); l.push_back({(now-run(s,B,0))/C[x].cost,x});} sort(l.begin(),l.end()); bool ok=false;
        for(int k=0;k<min<int>(5,l.size())&&!ok;k++){ auto s0=sel;auto i0=in;double n0=now,sp0=spent; int x=l[k].second; sel.erase(find(sel.begin(),sel.end(),x)); in[x]=0; spent-=C[x].cost; Set s; for(int y:sel)s.add(C[y]); now=run(s,B,0); fill(gain.begin(),gain.end(),1e18); in[x]=1; grow(); in[x]=0; for(int y:sel)in[y]=1; if(now>n0+tw*2e-4) ok=true; else {sel=s0;in=i0;now=n0;spent=sp0;} }
        if(!ok)break; }
    Set s; for(int x:sel)s.add(C[x]); vector<vector<array<int,5>>> out; double f=run(s,B*4,&out); fprintf(stderr,"finale: %.3f con %zu suoni, %.0f byte\n",f/tw,sel.size(),spent);
    for(int x:sel) printf("S %llu %d %d\n",(unsigned long long)C[x].k,C[x].hi,C[x].sp);
    for(size_t r=0;r<R.size();r++) for(auto&e:out[r]){ int q=e[0]&15,k=e[0]>>4; int id[4],ag[4]; for(int i=0;i<k;i++){id[i]=e[i+1];ag[i]=N[id[i]].row!=N[R[r][0]].row;} Key y=key(id,ag,k); int w=-1; for(size_t i=0;i<sel.size();i++){const Cand&z=C[sel[i]]; if(z.k==y.k&&y.root<=z.hi&&y.root>=z.hi-z.sp){w=i;break;}} printf("E %d %d %d %d",N[R[r][0]].row,q,w,k); for(int i=0;i<k;i++)printf(" %d",id[i]); puts(""); }
}
