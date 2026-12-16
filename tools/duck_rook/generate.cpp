#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../../src/duck_rook_rank.hpp"

using U=uint64_t;
static uint8_t rankv[64*64*64];
static uint32_t idx(int a,int r,int l){return (a*64+r)*64+l;}
static int sq(int r,int f){return r*8+f;}
static int transform(int s,int t){int r=s/8,f=s%8; switch(t){case 0:return sq(r,f);case 1:return sq(f,7-r);case 2:return sq(7-r,7-f);case 3:return sq(7-f,r);case 4:return sq(r,7-f);case 5:return sq(7-r,f);case 6:return sq(f,r);default:return sq(7-f,7-r);}}
static std::array<int,3> canon(int a,int r,int l){std::array<int,3> best{99,99,99};for(int t=0;t<8;t++){std::array<int,3>x{transform(a,t),transform(r,t),transform(l,t)};if(x<best)best=x;}return best;}
static uint32_t ci(int a,int r,int l){auto c=canon(a,r,l);return idx(c[0],c[1],c[2]);}
static int kingRep(int square){int best=64;for(int t=0;t<8;t++)best=std::min(best,transform(square,t));return best;}
static int repIndex(int square){int i=0;for(int s=0;s<64;s++)if(kingRep(s)==s){if(s==square)return i;++i;}return -1;}
static int pop(U x){return __builtin_popcountll(x);}
static U bit(int x){return U(1)<<x;}
struct Move{int to; U path; bool capKing; bool byKing;};
static int kingMoves(int from,int ownOther,int enemyKing,Move*out){int n=0,rr=from/8,ff=from%8;for(int dr=-1;dr<=1;dr++)for(int df=-1;df<=1;df++){if(!dr&&!df)continue;int y=rr+dr,x=ff+df;if(y<0||y>7||x<0||x>7)continue;int to=sq(y,x);if(to==ownOther)continue;out[n++]={to,bit(to),to==enemyKing,true};}return n;}
static int defenderMoves(int from,Move*out){int n=0,rr=from/8,ff=from%8;for(int dr=-1;dr<=1;dr++)for(int df=-1;df<=1;df++){if(!dr&&!df)continue;int y=rr+dr,x=ff+df;if(y<0||y>7||x<0||x>7)continue;int to=sq(y,x);out[n++]={to,bit(to),false,true};}return n;}
static int rookMoves(int from,int a,int r,int l,Move*out){int n=0;const int ds[4][2]={{1,0},{-1,0},{0,1},{0,-1}};for(auto&d:ds){int y=from/8+d[0],x=from%8+d[1];U path=0;while(y>=0&&y<8&&x>=0&&x<8){int to=sq(y,x);path|=bit(to);if(to==a||to==r)break;if(to==l){out[n++]={to,path,true,false};break;}out[n++]={to,path,false,false};y+=d[0];x+=d[1];}}return n;}
struct RootMoves{Move m[32];int n;};
static U empty(int a,int r,int l){return ~(bit(a)|bit(r)|bit(l));}
static RootMoves moves(int a,int r,int l){RootMoves z{};z.n=kingMoves(a,r,l,z.m);z.n+=rookMoves(r,a,r,l,z.m+z.n);return z;}
static bool bruteWitness(int a,int r,int l,uint8_t k,int oldDuck){auto ms=moves(a,r,l);for(int i=0;i<ms.n;i++){const Move&m=ms.m[i];if(m.path&bit(oldDuck))continue;if(m.capKing)return true;int a1=m.byKing?m.to:a,r1=m.byKing?r:m.to;U e=empty(a1,r1,l);while(e){int d=__builtin_ctzll(e);e&=e-1;if(d==oldDuck)continue;Move dm[8];int n=defenderMoves(l,dm),legal=0;bool safe=true;for(int j=0;j<n;j++){int to=dm[j].to;if(to==d)continue;++legal;if(to==a1){safe=false;break;}if(to==r1){if(k>1&&std::max(abs(a1/8-to/8),abs(a1%8-to%8))==1)continue;safe=false;break;}uint8_t cr=rankv[ci(a1,r1,to)];if(cr==0||cr>=k){safe=false;break;}}if(safe&&legal)return true;}}return false;}
static bool passMove(int a,int r,int l,const Move&m,uint8_t bound,U oldDomain,U&covered){
 int a1=a,r1=r,l1=l;if(m.capKing){covered|=oldDomain&~m.path;return true;}if(m.byKing)a1=m.to;else r1=m.to;
 Move dm[8];int nd=defenderMoves(l1,dm);U legal=0,bad=0;
 for(int j=0;j<nd;j++){int to=dm[j].to;legal|=bit(to);if(to==a1){bad|=bit(to);continue;}if(to==r1){if(bound>=1 && std::max(abs(a1/8-to/8),abs(a1%8-to%8))==1)continue;bad|=bit(to);continue;}uint8_t cr=rankv[ci(a1,r1,to)];if(cr==0||cr>bound)bad|=bit(to);}
 U afterEmpty=empty(a1,r1,l1);U safe=0;int nb=pop(bad), nl=pop(legal);
 if(nb==0){safe=afterEmpty;if(nl==1)safe&=~legal;}
 else if(nb==1 && (legal&bad) && (nl>1))safe=bad&afterEmpty;
 if(!safe)return false;
 U validOld=0;while(safe){int d=__builtin_ctzll(safe);safe&=safe-1;validOld|=oldDomain&~m.path&~bit(d);}covered|=validOld;return true;
}
static std::vector<uint32_t> states(){std::vector<uint32_t> v;for(int a=0;a<64;a++)for(int r=0;r<64;r++)for(int l=0;l<64;l++)if(a!=r&&a!=l&&r!=l&&ci(a,r,l)==idx(a,r,l))v.push_back(idx(a,r,l));return v;}
static std::vector<uint8_t> packedTable(){
 std::vector<uint8_t> values(10U*64U*64U,0U);
 for(int l=0;l<64;l++)if(kingRep(l)==l){int rep=repIndex(l);for(int a=0;a<64;a++)for(int r=0;r<64;r++)if(a!=r&&a!=l&&r!=l){uint32_t i=(uint32_t(rep)*64U+a)*64U+r;values[i]=rankv[ci(a,r,l)];}}
 std::vector<uint8_t> bytes((values.size()*5U+7U)/8U,0U);
 for(uint32_t i=0;i<values.size();i++){uint32_t off=i*5U;unsigned sh=off%8U;uint16_t v=uint16_t(values[i])<<sh;bytes[off/8U]|=uint8_t(v);if(sh>3U)bytes[off/8U+1U]|=uint8_t(v>>8U);}
 return bytes;
}
static uint8_t lookup(const std::vector<uint8_t>& bytes,int a,int r,int l){if(a<0||a>=64||r<0||r>=64||l<0||l>=64||a==r||a==l||r==l)return 0;int best=64,bt=0;for(int t=0;t<8;t++){int x=transform(l,t);if(x<best){best=x;bt=t;}}int rep=repIndex(best),aa=transform(a,bt),rr=transform(r,bt);uint32_t i=(uint32_t(rep)*64U+aa)*64U+rr,off=i*5U;unsigned sh=off%8U;uint16_t pair=bytes[off/8U];if(off/8U+1U<bytes.size())pair|=uint16_t(bytes[off/8U+1U])<<8U;return uint8_t((pair>>sh)&31U);}
static bool checkTable(const std::vector<uint8_t>& bytes){uint64_t digest=14695981039346656037ULL;uint32_t count=0;for(int a=0;a<64;a++)for(int r=0;r<64;r++)for(int l=0;l<64;l++)if(a!=r&&a!=l&&r!=l){uint8_t expected=rankv[ci(a,r,l)],actual=lookup(bytes,a,r,l);if(actual!=expected||litch_max::duck_chess_search_internal::RookWinRank(uint8_t(a),uint8_t(r),uint8_t(l))!=expected){std::fprintf(stderr,"lookup mismatch a=%d r=%d l=%d expected=%u packed=%u api=%u\n",a,r,l,expected,actual,litch_max::duck_chess_search_internal::RookWinRank(uint8_t(a),uint8_t(r),uint8_t(l)));return false;}++count;digest=(digest^uint64_t(idx(a,r,l)*32U+actual))*1099511628211ULL;for(int t=0;t<8;t++){int aa=transform(a,t),rr=transform(r,t),ll=transform(l,t);if(lookup(bytes,aa,rr,ll)!=expected||litch_max::duck_chess_search_internal::RookWinRank(uint8_t(aa),uint8_t(rr),uint8_t(ll))!=expected){std::fprintf(stderr,"symmetry mismatch a=%d r=%d l=%d symmetry=%d\n",a,r,l,t);return false;}}}for(auto x:std::array<std::array<int,3>,4>{{{{-1,2,3}},{{64,2,3}},{{2,2,3}},{{2,3,3}}}})if(lookup(bytes,x[0],x[1],x[2])!=0||litch_max::duck_chess_search_internal::RookWinRank(uint8_t(x[0]),uint8_t(x[1]),uint8_t(x[2]))!=0)return false;std::printf("lookup_layouts=%u all_symmetries=pass digest=%016llx table_bytes=%zu\n",count,(unsigned long long)digest,bytes.size());return count==249984U;}
static bool checkCoverage(const std::vector<uint32_t>& ps){uint32_t checked=0;for(auto id:ps){uint8_t k=rankv[id];if(!k)return false;int l=id%64,t=id/64,r=t%64,a=t/64;U domain=empty(a,r,l),legal=0,covered=0;auto ms=moves(a,r,l);for(int i=0;i<ms.n;i++)legal|=domain&~ms.m[i].path;covered=domain&~legal;for(int i=0;i<ms.n&&covered!=domain;i++){if(ms.m[i].capKing){covered|=domain&~ms.m[i].path;continue;}passMove(a,r,l,ms.m[i],uint8_t(k-1),domain,covered);}if(covered!=domain){std::fprintf(stderr,"old-duck coverage failure rank=%u a=%d r=%d l=%d\n",k,a,r,l);return false;}++checked;}std::printf("all_layout_witness_masks=%u pass\n",checked);return checked==ps.size();}
static bool sampleWitnesses(const std::vector<uint32_t>& ps){unsigned cases=0,picked[64]={};uint64_t digest=14695981039346656037ULL;for(auto id:ps){uint8_t k=rankv[id];if(!k||picked[k]>=16)continue;++picked[k];int l=id%64,t=id/64,r=t%64,a=t/64;U old=empty(a,r,l);while(old){int d=__builtin_ctzll(old);old&=old-1;if(!bruteWitness(a,r,l,k,d)){std::fprintf(stderr,"witness failure rank=%u a=%d r=%d l=%d duck=%d\n",k,a,r,l,d);return false;}++cases;digest=(digest^uint64_t(id*64+d))*1099511628211ULL;}}std::printf("sampled_direct_witnesses=%u digest=%016llx\n",cases,(unsigned long long)digest);return true;}
static std::string render(const std::vector<uint8_t>& bytes){std::ostringstream out;out<<"// Generated by tools/duck_rook/generate.cpp. Do not edit.\n";out<<"inline constexpr std::uint8_t kDuckRookRankData[] = {\n";for(size_t i=0;i<bytes.size();i++){if(i%16==0)out<<"    ";out<<unsigned(bytes[i]);if(i+1<bytes.size())out<<',';if(i%16==15||i+1==bytes.size())out<<'\n';else out<<' ';}out<<"};\n";return out.str();}
int main(int argc,char**argv){bool check=false;std::string path="src/duck_rook_rank_data.inc";if(argc>1){if(std::string(argv[1])=="--check"){check=true;if(argc>2)path=argv[2];}else if(std::string(argv[1])=="--output"){if(argc!=3){std::fprintf(stderr,"usage: generate [--check [path] | --output path]\n");return 2;}path=argv[2];}else{std::fprintf(stderr,"usage: generate [--check [path] | --output path]\n");return 2;}}
 auto ps=states();if(ps.size()!=31332U){std::fprintf(stderr,"canonical layout count mismatch: %zu\n",ps.size());return 1;}std::printf("canonical_layouts=%zu full_layouts=249984\n",ps.size());uint32_t total=0;for(unsigned iter=1;iter<=63;iter++){uint32_t changed=0;for(auto id:ps){if(rankv[id])continue;int l=id%64,t=id/64,r=t%64,a=t/64;U domain=empty(a,r,l),legal=0,covered=0;auto ms=moves(a,r,l);for(int i=0;i<ms.n;i++)legal|=domain&~ms.m[i].path;covered=domain&~legal;for(int i=0;i<ms.n&&covered!=domain;i++){if(ms.m[i].capKing){covered|=domain&~ms.m[i].path;continue;}passMove(a,r,l,ms.m[i],uint8_t(iter-1),domain,covered);}if(covered==domain){rankv[id]=uint8_t(iter);++changed;}}total+=changed;std::printf("rank=%u added=%u total=%u\n",iter,changed,total);if(!changed)break;}
 uint32_t hist[64]={};for(auto id:ps)hist[rankv[id]]++;for(int i=1;i<64;i++)if(hist[i])std::printf("rank_hist[%d]=%u\n",i,hist[i]);if(total!=ps.size()){std::fprintf(stderr,"rank saturation incomplete\n");return 1;}auto bytes=packedTable();if(bytes.size()!=25600U||!checkTable(bytes)||!checkCoverage(ps)||!sampleWitnesses(ps))return 1;const auto output=render(bytes);if(check){std::ifstream in(path,std::ios::binary);std::ostringstream actual;actual<<in.rdbuf();if(!in||actual.str()!=output){std::fprintf(stderr,"generated data differs from %s\n",path.c_str());return 1;}std::printf("--check passed for %s\n",path.c_str());}else{std::ofstream out(path,std::ios::binary);if(!out||!(out<<output)){std::fprintf(stderr,"cannot write %s\n",path.c_str());return 1;}std::printf("wrote %s bytes=%zu\n",path.c_str(),output.size());}return 0;}
