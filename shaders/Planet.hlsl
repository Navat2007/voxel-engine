// Traverse 32 and 8 group pages, then shape each nearby group on a 5^3 grid.
// See World.h for the shared layout of materials and packed links.
cbuffer Camera : register(b0) {
    float3 eye; float invWidth;
    float3 front; float invHeight;
    float3 right; float tanHalfFov;
    float3 up; float weight;
    float3 sun; float radius;
    float2 jitter; float time; float cloud;
    float rain; float snow; float haze; float reserved;
    float3 centre; float centrePad;
};
Buffer<uint> chunks : register(t0);
Buffer<uint> pages : register(t1);
Buffer<uint> bricks0 : register(t2);
Buffer<uint> bricks1 : register(t3);
Buffer<uint> bricks2 : register(t4);
Buffer<uint> bricks3 : register(t5);
Buffer<uint> atlas0 : register(t7);
Buffer<uint> atlas1 : register(t8);
Buffer<uint> atlas2 : register(t9);
Buffer<uint> atlas3 : register(t10);
Buffer<uint> links : register(t11);
Buffer<uint> tiles : register(t12);
Buffer<uint> patterns : register(t13);
static const uint BankMask=(1u<<BANK_BITS)-1u;
// The planet centre in fine cells, rounded the way the CPU lattice rounds it.
float3 centreFine() { return floor(centre*float(DENSITY*SUB)+.5); }

// CPU collects each modified word once, so threads cannot race on adjacent bytes.
Buffer<uint2> edits : register(t6);
RWBuffer<uint> outChunks : register(u0);
RWBuffer<uint> outPages : register(u1);
RWBuffer<uint> outBricks0 : register(u2);
RWBuffer<uint> outBricks1 : register(u3);
RWBuffer<uint> outBricks2 : register(u4);
RWBuffer<uint> outBricks3 : register(u5);
RWBuffer<uint> outLinks : register(u6);
RWBuffer<uint> outTiles : register(u7);
[numthreads(64,1,1)]
void csPatch(uint3 tid : SV_DispatchThreadID) {
    uint2 edit=edits[tid.x];
    if(edit.x==0xffffffffu) return;
    uint addr=edit.x&0x3fffffffu;
    switch(edit.x>>30) {
        case 0: outChunks[addr]=edit.y; break;
        case 1: outPages[addr]=edit.y; break;
        case 3:
            if(addr&(1u<<29)) outTiles[addr&0x1fffffffu]=edit.y;
            else outLinks[addr]=edit.y;
            break;
        case 2:
            switch(addr>>BANK_BITS) {
                case 0: outBricks0[addr&BankMask]=edit.y; break;
                case 1: outBricks1[addr&BankMask]=edit.y; break;
                case 2: outBricks2[addr&BankMask]=edit.y; break;
                case 3: outBricks3[addr&BankMask]=edit.y; break;
            }
            break;
    }
}

float4 vsMain(uint vertex : SV_VertexID) : SV_Position {
    return float4(vertex==1 ? 3.0 : -1.0, vertex==2 ? -3.0 : 1.0,0,1);
}

static const float3 palette[42] = {
    float3(0,0,0), float3(.39,.36,.35), float3(.49,.31,.20), float3(.98,.83,.59),
    float3(.29,.54,.24), float3(.53,.71,.27), float3(.40,.59,.35), float3(.91,.97,1),
    float3(.045,.25,.49), float3(.045,.51,.68), float3(.15,.80,.76),
    float3(.37,.21,.14), float3(.83,.74,.57), float3(.105,.355,.265), float3(.24,.51,.18),
    float3(.52,.72,.21), float3(.91,.68,.13), float3(.88,.40,.088), float3(.79,.22,.11),
    float3(.35,.61,.17), float3(.60,.78,.26), float3(.24,.57,.17), float3(1,.955,.81),
    float3(1,.63,.03), float3(.57,.37,1), float3(1,.39,.69), float3(1,.12,.08), float3(.53,.51,.50),
    float3(.92,.67,.36), float3(.76,.64,.27), float3(.18,.46,.24), float3(.25,.42,.29),
    float3(.50,.51,.34), float3(.65,.62,.34), float3(.34,.59,.31),
    float3(.86,.74,.36), float3(.21,.57,.28), float3(.52,.60,.38),
    float3(.13,.13,.14), float3(.62,.38,.26), float3(.72,.48,.30), float3(.45,.85,.95)
};
float random3(int3 p) {
    uint h=uint(p.x)*0x8da6b343u ^ uint(p.y)*0xd8163841u ^ uint(p.z)*0xcb1ab31fu;
    h=(h^(h>>16))*0x7feb352du;
    h=(h^(h>>15))*0x846ca68bu;
    return (h^(h>>16))*(1./4294967296.);
}
// Smooth value noise for clouds and precipitation. The voxel path uses its own
// random3 hash, so this shares the same look without touching the storage.
float vnoise(float3 p) {
    float3 i=floor(p), f=p-i;
    f=f*f*(3.-2.*f);
    float a=random3(int3(i)), b=random3(int3(i)+int3(1,0,0));
    float c=random3(int3(i)+int3(0,1,0)), d=random3(int3(i)+int3(1,1,0));
    float e=random3(int3(i)+int3(0,0,1)), g=random3(int3(i)+int3(1,0,1));
    float h=random3(int3(i)+int3(0,1,1)), k=random3(int3(i)+int3(1,1,1));
    return lerp(lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y),lerp(lerp(e,g,f.x),lerp(h,k,f.x),f.y),f.z);
}
// Cloud cover at a point of the shell. The sky and the ground shadow both read
// it, so a cloud that drifts overhead darkens the ground under it.
float cloudAt(float3 where) {
    const float3 p=where/95.+float3(time*.02,0.,time*.012);
    const float n=vnoise(p)*.65+vnoise(p*2.3)*.35;
    return smoothstep(1.-cloud,1.-cloud+.35,n);
}
// A surface group stores its material and a trim: SURFACE_BASE + slot*4 + trim.
// The list and the constants come from World.h through the build.
static const uint surfaceList[SURFACE_SLOTS]={SURFACE_LIST};
bool encoded(uint raw) { return raw>=SURFACE_BASE && raw<SURFACE_BASE+SURFACE_SLOTS*SURFACE_TRIM; }
uint decodeMaterial(uint raw) {
    if(encoded(raw)) return surfaceList[(raw-SURFACE_BASE)/SURFACE_TRIM];
    return raw&127u;
}
uint decodeTrim(uint raw) { return encoded(raw) ? (raw-SURFACE_BASE)%SURFACE_TRIM : 0u; }
uint topIndex(uint3 p) {
    uint3 q=p>>5;
    return q.x+GRID*(q.y+GRID*q.z);
}
uint pageIndex(uint3 p,uint page) {
    uint3 q=(p>>3)&3;
    return (page-256)*64+q.x+q.y*4+q.z*16;
}
uint packedWord(uint addr) {
    [branch] switch(addr>>BANK_BITS) {
        case 0: return atlas0[addr&BankMask];
        case 1: return atlas1[addr&BankMask];
        case 2: return atlas2[addr&BankMask];
        default: return atlas3[addr&BankMask];
    }
}
uint readBrick(uint3 p,uint address) {
    uint3 q=p&7;
    [branch] if(address&0x80000000u) {
        uint base=address&0x1fffffffu;
        uint bits=1u<<((address>>29)&3);
        uint offset=(q.x+q.y*8+q.z*64)*bits;
        uint data=packedWord(base+(offset>>5));
        uint index=(data>>(offset&31))&((1u<<bits)-1);
        [branch] if(bits==8) return index;
        uint table=packedWord(base+16*bits+(index>>2));
        return (table>>((index&3)*8))&255;
    }
    uint addr=(address-256)*128+(q.x>>2)+q.y*2+q.z*16;
    uint word=0;
    [branch] switch(addr>>BANK_BITS) {
        case 0: word=bricks0[addr&BankMask]; break;
        case 1: word=bricks1[addr&BankMask]; break;
        case 2: word=bricks2[addr&BankMask]; break;
        case 3: word=bricks3[addr&BankMask]; break;
    }
    return (word>>((q.x&3)*8))&255;
}
// An editable base byte with bit 7 set addresses 125 independent cells.
// Only these groups own writable storage. Others share CPU-generated masks.
uint groupAt(uint3 p,out uint address) {
    uint a=chunks[topIndex(p)];
    [branch] if(a>=256) a=pages[pageIndex(p,a)];
    address=0;
    [branch] if(a>=256) {
        uint3 q=p&7;
        address=(a-256)*512+q.x+q.y*8+q.z*64;
        a=readBrick(p,a);
    }
    return a;
}
uint materialAt(uint3 p) {
    uint addr;
    return decodeMaterial(groupAt(p,addr));
}
uint rawAt(uint3 p) {
    uint addr;
    uint node=groupAt(p,addr);
    [branch] if(node>=128) return (tiles[links[addr]*32+31]>>8)&255;
    return node;
}
uint originalAt(uint3 p) { return decodeMaterial(rawAt(p)); }
int family(uint m) {
    if(m==0 || (m>=8 && m<=31)) return -1;
    if(m==32 || m==33) return 1;
    if(m>=34 && m<=39) return 2;
    if(m>=43 && m<=47) return 3;
    if(m==42) return 5;
    return (m==40 || m==41 || (m>=56 && m<=58)) ? 4 : 0;
}
static const int3 axes[6]={int3(1,0,0),int3(-1,0,0),int3(0,1,0),int3(0,-1,0),int3(0,0,1),int3(0,0,-1)};
uint shapeId(uint3 c,uint raw) {
    uint m=decodeMaterial(raw);
    int kind=family(m);
    uint flags=0;
    [branch] if(kind==3 || kind==4) {
        int3 p=int3(c)*2-SIDE+1;
        int3 v=abs(p);
        int axis=v.x>=v.y ? 0 : 1;
        if(v.z>v[axis]) axis=2;
        [branch] if(kind==4) {
            uint d=2*axis+(p[axis]<0 ? 1 : 0);
            bool tip=family(originalAt(c+axes[d]))!=kind;
            flags=d*8+(tip ? 4 : 0)+((c.x*13+c.y*7+c.z*3)&3);
        } else if(axis!=0) kind=5+axis;
    }
    [branch] if(kind!=4) {
        [loop] for(int i=0;i<6;i++) {
            int other=family(originalAt(c+axes[i]));
            bool joined=kind>=3 ? (other==3 || other==5) : other==kind;
            if(joined) flags|=1u<<i;
        }
    }
    return (kind*64+flags)*SURFACE_TRIM+decodeTrim(raw);
}
// Sample one fine voxel. This is also the diagnostic path for the CPU/GPU
// material comparison in the physics recording.
uint fineAt(uint3 f) {
    uint3 c=f/SUB;
    uint3 q=f-c*SUB;
    uint i=q.x+SUB*(q.y+SUB*q.z);
    uint address;
    uint a=groupAt(c,address);
    if(!a) return 0;
    [branch] if(a>=128) return (tiles[links[address]*32+i/4]>>((i&3)*8))&255;
    uint m=decodeMaterial(a);
    [branch] if(m>=8 && m<=31) {
        // Sixty-four bits on the CPU, so the shader compares in float: the
        // boundary moves by less than a twentieth of a cell.
        float3 s=float3(int3(f)-SIDE/2*SUB)-centreFine();
        return dot(s,s)+s.x+s.y+s.z<float(SEA_CELLS)*float(SEA_CELLS) ? m : 0;
    }
    uint mask=patterns[shapeId(c,a)*4+(i>>5)];
    return (mask>>(i&31))&1 ? m : 0;
}

float4 psFineCheck(float4 pixel : SV_Position) : SV_Target {
    uint i=uint(pixel.x)+uint(front.x)*uint(pixel.y);
    if(i>=32768) return 0;
    int3 xyz=int3(i&31,(i>>5)&31,i>>10)*2-32;
    uint3 q=uint3(int3(eye)+xyz+SIDE/2*SUB);
    return float4(fineAt(q)/255.,0,0,1);
}

struct Hit { uint material; float distance; float3 normal; uint3 cell; uint3 fine; };

bool traverseGroup(uint3 c,uint node,uint addr,float3 start,float3 dir,float3 inverse,
                   float3 positive,float3 side,float limit,inout Hit hit) {
    bool custom=node>=128;
    bool sea=node>=8 && node<=31;
    uint tile=0;
    uint4 bits=0;
    [branch] if(custom) tile=links[addr]*32;
    else if(!sea) {
        uint k=shapeId(c,node)*4;
        bits=uint4(patterns[k],patterns[k+1],patterns[k+2],patterns[k+3]);
    }
    // Work in group-local coordinates to avoid losing the fractional part
    // of boundary distances when looking at the far side of the planet.
    float3 o=(start-float3(c))*SUB;
    int3 q=int3(clamp(floor(o+dir*(hit.distance*(DENSITY*SUB))),0,SUB-1));
    float3 norm=hit.normal;
    float t=hit.distance*(DENSITY*SUB);
    [loop] for(int j=0;j<3*SUB;j++) {
        uint i=q.x+SUB*(q.y+SUB*q.z);
        uint m=0;
        [branch] if(custom) m=(tiles[tile+i/4]>>((i&3)*8))&255;
        else if(sea) {
            float3 s=float3((int3(c)-SIDE/2)*SUB+q)-centreFine();
            if(dot(s,s)+s.x+s.y+s.z<float(SEA_CELLS)*float(SEA_CELLS)) m=node;
        } else if((bits[i>>5]>>(i&31))&1) m=node;
        if(m) {
            hit.material=m;
            hit.distance=t*(1./(DENSITY*SUB));
            hit.normal=norm;
            hit.cell=c;
            hit.fine=c*SUB+uint3(q);
            return true;
        }
        float3 next=(q+positive-o)*inverse;
        t=min(next.x,min(next.y,next.z));
        if(t>=limit*(DENSITY*SUB)) break;
        norm=-side*step(next,t);
        q-=int3(norm);
        if(any(uint3(q)>=SUB)) break;
    }
    return false;
}

Hit castRay(float3 origin,float3 direction,float limit,uint budget) {
    Hit hit=(Hit)0;
    float3 positive=step(0,direction);
    float3 side=positive*2-1;
    float3 inverse=side / max(abs(direction),1.e-7);
    float3 start=origin*DENSITY+SIDE*.5;
    float3 p=start;
    [loop] for(uint steps=0;steps<budget;++steps) {
        uint3 c=uint3(p);
        if(any(c>=SIDE)) break;
        uint a=chunks[topIndex(c)];
        uint mask=31,addr=0;
        [branch] if(a>=256) {
            a=pages[pageIndex(c,a)];
            mask=7;
            [branch] if(a>=256) {
                uint3 q=c&7;
                addr=(a-256)*512+q.x+q.y*8+q.z*64;
                a=readBrick(c,a);
                mask=0;
            }
        }
        [branch] if((a&127)!=0) {
            float3 relative=(origin-eye)+direction*hit.distance;
            [branch] if(a>=128 || dot(relative,relative)<DETAIL*DETAIL) {
                if(traverseGroup(c,a,addr,start,direction,inverse,positive,side,limit,hit)) return hit;
                mask=0;
            } else {
                hit.material=a;
                hit.cell=c;
                hit.fine=c*SUB+SUB/2;
                return hit;
            }
        }
        float3 wall=float3(c & ~mask) + positive*(mask+1);
        float3 t=(wall-start)*inverse;
        float next=min(t.x,min(t.y,t.z));
        if(next>=limit*DENSITY) break;
        // A grazing ray can round across two faces on consecutive iterations.
        // Only crossed axes may leave the current region. The half-cell bias
        // selects an integer cell, all distances still use the original ray.
        float3 crossed=step(t,next);
        hit.normal=-side*crossed;
        hit.distance=next*(1./DENSITY);
        float3 lo=float3(c & ~mask);
        p=lerp(clamp(start+direction*next,lo,lo+mask+.5),wall+side*.5,crossed);
    }
    return hit;
}

float ambientVisibility(Hit hit,float3 hitPos) {
    int3 face=int3(hit.normal);
    int3 t=abs(face.yzx);
    int3 b=abs(face.zxy);
    int3 outside=int3(hit.cell)+face;
    float3 uv=hitPos*DENSITY+SIDE*.5-hit.cell;
    float x=dot(t,uv), y=dot(b,uv);
    float ox=lerp(float(materialAt(outside-t)>0),float(materialAt(outside+t)>0),x);
    float oy=lerp(float(materialAt(outside-b)>0),float(materialAt(outside+b)>0),y);
    return saturate(1-.28*(ox+oy));
}

// Sky light: the zenith ray costs almost nothing, because open air skips whole
// chunks. Only when it is blocked do two tilted rays tell a cave roof, which
// closes every direction, from a tree crown, which leaves the sides open.
// Water lets the sky through, so a sea floor is not treated as enclosed.
bool openSky(Hit h) { return h.material==0 || (h.material>=8 && h.material<=31); }
float skyLight(float3 pos,float3 n) {
    float3 start=pos+n*.03;
    if(openSky(castRay(start,n,64.,160))) return 1.;
    float3 t=normalize(cross(n,abs(n.y)<.85 ? float3(0,0,1) : float3(1,0,0)));
    bool open=openSky(castRay(start,normalize(n+t),64.,160))
           || openSky(castRay(start,normalize(n-t),64.,160));
    return open ? .62 : .07;
}

float3 sky(float3 ro,float3 dir,float nearGround,float impact) {
    float3 n=normalize(ro);
    float skyY=dot(n,dir);
    float light=smoothstep(-.24,.28,dot(n,sun));
    float glow=saturate(dot(dir,sun));
    float3 horizon=lerp(float3(1.05,.80,.52),float3(.66,.88,1.21),light);
    float3 daySky=lerp(horizon,float3(.073,.35,.93),sqrt(saturate(skyY+.08)));
    daySky+=(pow(glow,18)*.4+pow(glow,220)*2)*float3(1,.82,.55);
    float3 space=float3(.002,.005,.017)+float3(.006,.011,.021)*(.5+.5*dir.y);
    float stars=random3(int3(floor(dir*930)));
    space+=float3(.66,.79,.96)*smoothstep(.9984,1,stars)*.85*(1-saturate(nearGround*light*1.65));
    float halo=exp(-max(impact-radius,0)*.014);
    float3 rimN=normalize(ro-dir*min(0,dot(ro,dir))+.0001);
    space+=float3(.045,.28,.66)*halo*(.19+saturate(.25+dot(rimN,sun)));
    float3 c=lerp(space,daySky,nearGround*light);
    return c+float3(4,3.8,2.9)*smoothstep(.99980,.99993,glow);
}

float3 shade(Hit hit,float3 pos,float3 dir,float distance,float nearGround) {
    // Water stores 24 depth classes between sand and wood. The palette uses 3 anchors.
    uint raw=decodeMaterial(hit.material);
    bool liquid=raw>=8 && raw<=31;
    uint m=liquid ? 8 : (raw>=32 ? raw-21 : raw);
    const float3 posC=pos-centre;
    float3 n=normalize(posC);
    // The surface is a staircase at the 0,5 group scale. Blending the face
    // normal toward the local up keeps a riser from shading much darker than
    // the tread next to it, which otherwise draws a lattice over every slope.
    float3 face=normalize(lerp(hit.normal,n,.5));
    float3 tint=palette[m];
    float shore=0;
    float3 bottom=0;
    if(liquid) {
        float depth=raw-8;
        // After digging and flooding, the generated depth classes can be stale.
        // Near the eye, measure the real water column and sample its bed.
        [branch] if(distance<185) {
            float measured=0;
            // The first two units resolve individual droplets and a
            // partially filled group. Deep columns can take longer steps.
            [loop] for(int k=1;k<=12*DENSITY*SUB;) {
                int stride=(k<=2*DENSITY*SUB ? 1 : SUB);
                uint3 q=uint3(float3(hit.fine)+.5-n*k);
                uint below=distance<DETAIL ? fineAt(q) : materialAt(uint3(float3(hit.cell)+.5-n*(float(k)/SUB)));
                if(below<8 || below>31) {
                    if(below!=0) {
                        bottom=palette[below>=32 ? below-21 : below];
                        shore=1-smoothstep(0,7,measured);
                    }
                    break;
                }
                measured+=float(stride)/(DENSITY*SUB);
                k+=stride;
            }
            depth=lerp(min(23,measured*1.6),depth,smoothstep(115,185,distance));
        }
        tint=lerp(palette[10],palette[9],smoothstep(0,10,depth));
        tint=lerp(tint,palette[8],smoothstep(8,23,depth));
        tint=lerp(tint,tint*float3(.84,.80,1.04),smoothstep(.42,.91,abs(n.y)));
    }
    bool plant=(m>=13 && m<=26) || (m>=35 && m<=37);
    float noise=random3(distance<DETAIL ? hit.fine : hit.cell);
    float patch=random3(hit.cell);
    float grains=lerp(.89,1.10,noise)*lerp(.95,1.05,patch);
    if(m==12 && random3(hit.cell>>1)<.23) tint*=.40;
    if(m==27 || m==28) {
        float band=sin(length(posC)*.47 + sin(dot(pos,float3(.064,.021,.037))));
        tint*=1+band*(m==28 ? .055 : .09);
    }
    // Rain darkens the ground it lands on.
    float3 albedo=tint*tint*(liquid ? .94+.12*noise : grains*(1.-.22*rain));
    float altitude=dot(n,sun);
    float day=smoothstep(-.17,.23,altitude);
    float lambert=saturate(dot(sun,face));
    float sunlight=saturate(altitude);
    float visible=day;
    if(day>.01 && (!liquid || distance<185)) {
        // Every accumulated sample carries its own sub-pixel jitter, so bending
        // the sun ray by it turns a hard shadow edge into a soft one.
        float3 soft=normalize(sun+float3(jitter.x,jitter.y,-jitter.x)*.06);
        float3 start=pos+hit.normal*.012+soft*.012;
        Hit blocker=castRay(start,soft,222,128*DENSITY);
        if(blocker.material!=0) {
            // The surface is a staircase at the 0,5 group scale, so a riser half
            // a unit away would shade every tread beside it and draw a lattice
            // over the whole slope. Only a blocker further off is a shadow.
            const float reach=smoothstep(.4f,2.f,blocker.distance);
            visible*=lerp(.62f,plant ? .12f : .035f,reach);
        }
        // The shell the sky draws also shades the ground: a cloud between this
        // point and the sun dims the direct light under it.
        const float shell=radius+150.;
        const float sb=dot(posC,soft), sc=dot(posC,posC)-shell*shell;
        const float sdisc=sb*sb-sc;
        if(sdisc>0. && cloud>.01) visible*=1.-.7*cloudAt(posC+soft*(-sb+sqrt(sdisc)));
    }
    float ao=1;
    if(distance<185) ao=lerp(ambientVisibility(hit,pos),1,smoothstep(85,185,distance));
    // Without this a cave is lit exactly like an open meadow: nothing in the
    // lighting above knows whether the sky is reachable.
    const float sky=skyLight(pos,n);
    float slope=saturate(dot(face,n)*.5+.5);
    float3 ambient=lerp(float3(.22,.136,.105),float3(.255,.355,.49),slope);
    ambient*=lerp(float3(.18,.24,.46),float3(1,1,1),day)*sky;
    float diffuse=lerp(lambert,sunlight,plant ? .61 : .39);
    float3 direct=float3(1.83,1.51,.99)*visible*(diffuse+.10);
    float3 color=albedo*(ambient*ao*ao+direct*ao);
    if(plant) {
        float scatter=pow(saturate(dot(dir,sun)),4);
        color+=albedo*float3(.75,.59,.19)*day*(.07+.8*visible*scatter);
        if(m>=22 && m<=26) color+=albedo*.28*day;
    }
    if(liquid) {
        float3 wave=normalize(lerp(n,face,.16));
        // Living water: the normal drifts with a slow noise, so the glint and
        // the reflection move instead of freezing like glass. The swell fades
        // with distance, where it would only shimmer.
        const float swell=1.-smoothstep(150.,600.,distance);
        if(swell>0.) {
            const float3 wp=pos*.31+float3(time*.33,time*.21,time*.27);
            const float3 drift=float3(vnoise(wp),vnoise(wp+19.7),vnoise(wp+47.3))-.5;
            // Rain roughens the surface with a faster, finer ripple.
            float3 ripple=0.;
            if(rain>.01) {
                const float3 rp=pos*1.7+float3(time*2.1,time*1.7,time*1.9);
                ripple=(float3(vnoise(rp),vnoise(rp+11.3),vnoise(rp+29.1))-.5)*(.5*rain);
            }
            wave=normalize(wave+(drift*.24+ripple)*swell);
        }
        float spec=pow(saturate(dot(reflect(dir,wave),sun)),130);
        float fresnel=pow(1-saturate(dot(-dir,n)),4);
        float local=1-smoothstep(115,185,distance);
        float3 bed=bottom*bottom*float3(.47,.76,.82);
        float3 waterTint=lerp(albedo,bed,.42*shore*local);
        float sunlit=lerp(day,visible,local);
        color=waterTint*(.115+day*.36+sunlit*(.12+.85*sunlight)+.12*lambert)*ao;
        color+=day*(float3(.32,.68,.94)*fresnel+float3(1,.91,.72)*spec*sunlit);
        color+=day*local*float3(.04,.09,.13)*saturate(dot(wave,n));
    }
    float horizon=1-saturate(dot(-dir,n));
    float3 air=lerp(float3(.018,.056,.145),float3(.21,.59,1.04),day);
    air=lerp(air,float3(.42,.45,.48)*(.25+.75*day),haze*.6);
    float fog=1-exp(-distance*distance*(.000008+haze*.00006));
    float backLight=pow(saturate(dot(dir,sun)),6)*day;
    air=lerp(air,float3(1.45,.99,.49),.8*backLight);
    color=lerp(color,air,nearGround*fog*.59*sky);
    color+=float3(.46,.29,.12)*nearGround*backLight*(1-exp(-distance*.019));
    color+=air*(1-nearGround)*pow(horizon,3)*.65;
    return color;
}

float4 traceScene(float4 pixel,bool coverage) {
    float2 uv=(pixel.xy+jitter)*float2(invWidth,invHeight)*2-1;
    float3 dir=normalize(front+tanHalfFov*(uv.x*right*invHeight/invWidth-uv.y*up));
    // Everything radial is measured from the planet centre, which on a large
    // planet lies far outside the cube of chunks around the camera.
    const float3 eyeC=eye-centre;
    float closest=-dot(eyeC,dir);
    float3 offset=eyeC+dir*max(closest,0);
    float impact=length(offset);
    float nearGround=1-smoothstep(radius+160,radius+450,length(eyeC));
    float3 color;
    float3 closestPoint=eyeC+dir*closest;
    float delta=OUTER_RADIUS*OUTER_RADIUS-dot(closestPoint,closestPoint);
    // The loaded window is a cube, and on a large planet it sits deep inside
    // the shell: clip the ray to it as well, or the walk leaves the chunks at
    // once and every pixel turns into sky.
    const float3 boxStart=eye*DENSITY+SIDE*.5;
    const float3 inv=1./dir;
    const float3 boxLo=float3(0.,0.,0.), boxHi=float3(float(SIDE),float(SIDE),float(SIDE));
    const float3 tA=(boxLo-boxStart)*inv, tB=(boxHi-boxStart)*inv;
    const float3 tLo=min(tA,tB), tHi=max(tA,tB);
    // The slab test runs in group cells while the walk measures world units.
    const float enter=max(max(tLo.x,tLo.y),max(tLo.z,0))/DENSITY;
    const float leave=min(min(tHi.x,tHi.y),tHi.z)/DENSITY;
    Hit hit=(Hit)0;
    float start=0;
    [branch] if(delta>0 && leave>enter) {
        const float halfChord=sqrt(delta);
        start=max(max(0,closest-halfChord),enter);
        const float limit=min(closest+halfChord,leave)-start;
        // The budget bounds a walk that never finds anything. A large planet
        // puts the horizon ten times further away, so it needs ten times more.
        if(limit>0) hit=castRay(eye+dir*start,dir,limit,768*DENSITY*10);
    }
    if(coverage) {
        // A window holds part of the planet, so a ray has to find the ground
        // only where its whole band of terrain heights lies inside the cube.
        // On a planet that fits the window the band always does, which leaves
        // the check exactly as strict as it was.
        const float b2=dot(closestPoint,closestPoint);
        const float outer=(radius+float(MAX_LAND))*(radius+float(MAX_LAND))-b2;
        const float inner=(radius+float(MIN_LAND))*(radius+float(MIN_LAND))-b2;
        const float tTop=closest-sqrt(max(outer,0.));
        const float tBottom=closest-sqrt(max(inner,0.));
        // The camera may already stand inside the band of terrain heights,
        // so the ray starts at the eye, not at the top of the band.
        bool expected=impact<radius-3 && delta>0 && leave>enter
                    && max(tTop,0.)>=enter && tBottom<=leave;
        return float4(expected && hit.material==0,expected,0,1);
    }
    if(hit.material==0) color=sky(eyeC,dir,nearGround,impact);
    else {
        float dist=start+hit.distance;
        color=shade(hit,eye+dir*dist,dir,dist,nearGround);
    }
    // Clouds sit on a shell above the terrain. The ray meets it once, so one
    // noise lookup per pixel is enough and the cost stays flat.
    const float tScene=hit.material ? start+hit.distance : 1.e9;
    const float Rc=radius+150.;
    const float bq=dot(eyeC,dir), cq=dot(eyeC,eyeC)-Rc*Rc, disc=bq*bq-cq;
    const float tCloud=-bq+sqrt(max(disc,0.));
    if(disc>0. && tCloud<tScene && cloud>.01) {
        const float cover=cloudAt(eyeC+dir*tCloud);
        const float lit=smoothstep(-.24,.28,dot(normalize(eyeC),sun));
        const float3 tone=lerp(float3(.26,.29,.34),float3(1.22,1.19,1.15),saturate(lit*(1.-cloud*.55)));
        color=lerp(color,tone,cover*.85);
    }
    // Precipitation is drawn in screen space. The CPU zeroes it when a ray
    // upward from the camera hits a roof, so it never falls inside a cave.
    if(rain>.01 || snow>.01) {
        float drops=0.;
        if(rain>.01) {
            const float2 p=pixel.xy*float2(.09,.018)+float2(0.,time*6.);
            const float2 cell=floor(p), f=frac(p);
            const float h=random3(int3(cell,7));
            const float x=abs(f.x-.5-(h-.5)*.5);
            drops+=(1.-smoothstep(0.,.05,x))*smoothstep(0.,.3,f.y)*(1.-smoothstep(.6,1.,f.y))*step(.5,h)*rain;
        }
        if(snow>.01) {
            const float2 p=pixel.xy*.07+float2(sin(time*.3+pixel.y*.01)*.6,time*1.1);
            const float2 cell=floor(p), f=frac(p);
            const float h=random3(int3(cell,17));
            const float2 o=float2(h,random3(int3(cell,19)))-.5;
            drops+=(1.-smoothstep(.04,.18,length(f-.5-o*.5)))*step(.45,h)*snow;
        }
        color=lerp(color,float3(.72,.78,.86),saturate(drops)*.6);
    }
    float2 vignette=uv*.57;
    color*=1-.15*dot(vignette,vignette);
    color=(color*(1+.12*color))/(1+.60*color);
    return float4(pow(saturate(color),1./2.2),weight);
}
float4 psMain(float4 pixel : SV_Position) : SV_Target { return traceScene(pixel,false); }
float4 psCoverage(float4 pixel : SV_Position) : SV_Target { return traceScene(pixel,true); }
