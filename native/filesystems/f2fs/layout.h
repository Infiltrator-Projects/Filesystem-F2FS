/* SPDX-License-Identifier: GPL-3.0-or-later
 * Single-device, offline F2FS layout. Conventional 4 KiB blocks, 512
 * blocks per segment. The six current segments are empty. Closed data
 * segments use SSA summaries. Each checkpoint generation names its
 * own node segment, directory block and NAT/SIT shadow pages.
 * Field references: f2fs-tools include/f2fs_fs.h, mkfs/f2fs_format.c
 * and the F2FS directory hash (lib/libf2fs.c, GPL-2.0-or-later).
 */
enum { SEG=512, CP=512, SIT=1536, NAT=2560, SSA=3584, MAIN=4608,
       FILES=(B-2384)/8-2, RUNS=48, NAME_LIMIT=255, NIDS=B/9,
       MAX_DATA=923+(NIDS-6)*1018,
       MAX_SEG=1015, FIRST=MAIN+10*SEG, SPARE=8, SIT_PAGES=19 };
typedef struct {unsigned at,n;} Run;
typedef struct {
    char name[NAME_LIMIT+1];
    unsigned len,size,count,stamp;
    Run run[RUNS];
    uint16_t nid[NIDS]; /* native node offset -> persistent node identifier */
} File;
typedef struct {
    unsigned total,segments,end,created,sector_log,bank;
    uint64_t version;
    uint8_t uuid[16],label[64];
    File file[FILES];
} State;
typedef struct {
    uint8_t sit[SIT_PAGES][B],nat[B],cp[B],root[B],nodes[B];
    unsigned bank,data,nodes_at,valid,nnode,nfile,free_segments;
} Image;
static void p16(uint8_t *p,unsigned x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);}
static void p32(uint8_t *p,unsigned x){p16(p,x);p16(p+2,x>>16);}
static void p64(uint8_t *p,uint64_t x){p32(p,(unsigned)x);p32(p+4,(unsigned)(x>>32));}
static void *reserve(const Volume *v,size_t n){return v->h->allocate(v->h->context,n);}
static void release(const Volume *v,void *p){if(p)v->h->release(v->h->context,p);}
static unsigned now(const Volume *v)
{return v->h->realtime_ns?(unsigned)(v->h->realtime_ns(v->h->context)/1000000000u):0;}
static int barrier(const Volume *v){return v->h->flush(v->h->context)?IFS_FS_IO_ERROR:0;}
static int raw_write(const Volume *v,unsigned b,const uint8_t *page)
{
    if(v->h->cancelled&&v->h->cancelled(v->h->context))return IFS_FS_BUSY;
    return ifs_fs_host_write_bytes_v2(v->h,(uint64_t)b*B,page,B);
}
static int page_io(const Volume *v,unsigned block,const uint8_t *page,int verify)
{
    int rc=verify?0:raw_write(v,block,page);if(rc)return rc;
    uint8_t actual[B];rc=disk_block(v,block,actual);if(rc)return rc;
    if(!equal(actual,page,B))return verify?IFS_FS_CORRUPT:IFS_FS_IO_ERROR;
    return 0;
}
static unsigned blocks(unsigned size){return (size+B-1)/B;}
static unsigned dnodes(unsigned n){return n<=923?0:(n-923+1017)/1018;}
static unsigned node_offset(unsigned d){return d+1+(d>=2);}
static unsigned dnid(const File *f,unsigned d){return f->nid[node_offset(d)];}
/* Keep all existing identifiers, including those assigned by earlier
 * versions. This preserves owners in the previous checkpoint's summaries. */
static int node_table(State *s,int assign)
{
    uint8_t used[NIDS]={0};
    unsigned room=FILES;
    for(unsigned i=0;i<FILES;i++){
        File *f=s->file+i;
        if(!f->len)continue;
        unsigned slots=(f->len+7)/8;
        if(slots>room||blocks(f->size)>MAX_DATA)return IFS_FS_NO_SPACE;
        room-=slots;
        unsigned d=dnodes(blocks(f->size)),count=1+d+(d>2);
        for(unsigned j=0;j<count;j++){
            unsigned id=f->nid[j];
            if(!id&&assign)continue;
            if(id<4||id>=NIDS||used[id])return IFS_FS_CORRUPT;
            used[id]=1;
        }
        for(unsigned j=count;j<NIDS;j++)f->nid[j]=0;
    }
    if(assign){
        unsigned cursor=4;
        for(unsigned i=0;i<FILES;i++){
            File *f=s->file+i;
            if(!f->len)continue;
            unsigned d=dnodes(blocks(f->size)),count=1+d+(d>2);
            for(unsigned j=0;j<count;j++)if(!f->nid[j]){
                while(cursor<NIDS&&used[cursor])cursor++;
                if(cursor==NIDS)return IFS_FS_NO_SPACE;
                f->nid[j]=(uint16_t)cursor++;
            }
        }
    }
    return 0;
}
static unsigned ptr_at(const File *f,unsigned k)
{
    for(unsigned j=0;j<f->count;j++){
        if(k<f->run[j].n)return f->run[j].at+k;
        k-=f->run[j].n;
    }
    return 0;
}
static int geometry(const Volume *v,State *s)
{
    uint64_t bytes=v->h->volume_bytes;
    if(bytes<(128u<<20)||bytes>UINT64_C(2147483648)||bytes%(SEG*B))
        return IFS_FS_UNSUPPORTED;
    clear_bytes(s,sizeof(*s));s->total=(unsigned)(bytes/B);
    s->segments=s->total/SEG-MAIN/SEG;s->end=s->total-SPARE*SEG;
    s->sector_log=9;
    while(s->sector_log<12&&(1u<<s->sector_log)<v->h->logical_sector_bytes)s->sector_log++;
    return (1u<<s->sector_log)==v->h->logical_sector_bytes?0:IFS_FS_UNSUPPORTED;
}
static void superblock(const State *s,uint8_t *page)
{
    clear_bytes(page,B);uint8_t *p=page+1024;
    p32(p,MAGIC);p16(p+4,1);p16(p+6,0);
    p32(p+8,s->sector_log);p32(p+12,12-s->sector_log);
    p32(p+16,12);p32(p+20,9);p32(p+24,1);p32(p+28,1);
    p64(p+36,s->total);p32(p+44,s->segments);p32(p+48,s->segments+8);
    for(unsigned i=0;i<4;i++)p32(p+52+i*4,2);
    p32(p+68,s->segments);p32(p+72,CP);p32(p+76,CP);
    p32(p+80,SIT);p32(p+84,NAT);p32(p+88,SSA);p32(p+92,MAIN);
    p32(p+96,3);p32(p+100,1);p32(p+104,2);
    copy_bytes(p+108,s->uuid,16);copy_bytes(p+124,s->label,sizeof(s->label));
}
/* Native dentry name hash. Dot entries have the reserved zero hash. */
static uint32_t filename_hash(const char *name,unsigned n)
{
    uint32_t a=0x67452301u,b=0xefcdab89u;
    while(n){
        uint32_t pad=n*0x01010101u,w[4]={pad,pad,pad,pad};
        unsigned part=n>16?16:n;
        for(unsigned j=0;j<part;j++)w[j/4]=(w[j/4]<<8)+(uint8_t)name[j];
        uint32_t x=a,y=b,sum=0;
        for(unsigned j=0;j<16;j++){
            sum+=0x9e3779b9u;
            x+=((y<<4)+w[0])^(y+sum)^((y>>5)+w[1]);
            y+=((x<<4)+w[2])^(x+sum)^((x>>5)+w[3]);
        }
        a+=x;b+=y;name+=part;n-=part;
    }
    return a;
}
static unsigned entry(uint8_t *page,unsigned k,const char *name,unsigned n,unsigned id)
{
    unsigned slots=(n+7)/8;
    uint8_t *p=page+30+11*k;
    p32(p,id==3?0:filename_hash(name,n));p32(p+4,id);
    p16(p+8,n);p[10]=id==3?2:1;
    copy_bytes(page+2384+8*k,name,n);
    while(slots--){page[k/8]|=(uint8_t)(1u<<(k%8));k++;}
    return k;
}
static void root_page(const State *s,uint8_t *p)
{
    clear_bytes(p,B);unsigned k=entry(p,0,".",1,3);k=entry(p,k,"..",2,3);
    for(unsigned i=0;i<FILES;i++)if(s->file[i].len)
        k=entry(p,k,s->file[i].name,s->file[i].len,s->file[i].nid[0]);
}
static void set_msb(uint8_t *p,unsigned b){p[b/8]|=(uint8_t)(128u>>(b%8));}
static uint8_t *sit_entry(Image *m,unsigned seg){return m->sit[seg/55]+(seg%55)*74;}
static int claim(Image *m,unsigned b,unsigned type)
{
    unsigned seg=(b-MAIN)/SEG,k=b%SEG;
    if(b<MAIN||seg>=MAX_SEG)return IFS_FS_CORRUPT;
    uint8_t *p=sit_entry(m,seg);unsigned count=le16(p)&1023u;
    if(msb(p+2,k)||(count&&(le16(p)>>10)!=type))return IFS_FS_CORRUPT;
    if(!count)m->free_segments--;
    p16(p,(type<<10)|(count+1));set_msb(p+2,k);m->valid++;return 0;
}
static void nat_entry(Image *m,unsigned id,unsigned owner,unsigned b)
{
    uint8_t *p=m->nat+id*9;p32(p+1,owner);p32(p+5,b);
}
static void add_node(Image *m,unsigned id,unsigned owner)
{
    unsigned physical=m->nodes_at+id-3;
    nat_entry(m,id,owner,physical);
    p32(m->nodes+(id-3)*7,id);
    (void)claim(m,physical,3);m->nnode++;
}
static int describe(const State *s,Image *m)
{
    clear_bytes(m,sizeof(*m));m->bank=s->bank;
    m->data=MAIN+(6+s->bank)*SEG;m->nodes_at=MAIN+(8+s->bank)*SEG;
    m->free_segments=s->segments-6;m->nfile=1;
    for(unsigned i=0;i<6;i++)p16(sit_entry(m,i),i<<10);
    m->nodes[4091]=1;p32(m->root,3);
    nat_entry(m,1,1,1);nat_entry(m,2,2,1);add_node(m,3,3);
    int rc=claim(m,m->data,0);if(rc)return rc;
    for(unsigned i=0;i<FILES;i++){
        const File *f=s->file+i;if(!f->len)continue;
        unsigned id=f->nid[0],n=blocks(f->size),direct=dnodes(n);
        if(n>MAX_DATA||f->count>RUNS)return IFS_FS_CORRUPT;
        add_node(m,id,id);m->nfile++;
        if(direct>2)add_node(m,f->nid[3],id);
        for(unsigned j=0;j<direct;j++)add_node(m,dnid(f,j),id);
        unsigned seen=0;
        for(unsigned j=0;j<f->count;j++){
            Run r=f->run[j];
            if(r.at<FIRST||r.at>=s->end||!r.n||r.n>s->end-r.at||r.n>n-seen)
                return IFS_FS_CORRUPT;
            for(unsigned k=0;k<r.n;k++){rc=claim(m,r.at+k,1);if(rc)return rc;}
            seen+=r.n;
        }
        if(seen!=n)return IFS_FS_CORRUPT;
    }
    uint8_t *c=m->cp;
    p64(c,s->version);p64(c+8,(s->segments-SPARE)*SEG);p64(c+16,m->valid);
    p32(c+24,6);p32(c+28,SPARE);p32(c+32,m->free_segments);
    for(unsigned i=0;i<8;i++){
        p32(c+36+4*i,i<3?i+3:UINT32_MAX);
        p32(c+84+4*i,i<3?i:UINT32_MAX);
    }
    p32(c+132,1);p32(c+136,8);p32(c+140,1);p32(c+144,m->nnode);
    /* Preserve the earlier free-NID hint when it is still available. */
    unsigned hint=404;
    while(hint<NIDS&&le32(m->nat+hint*9+5))hint++;
    p32(c+148,m->nfile);p32(c+152,hint);p32(c+156,64);p32(c+160,64);
    p32(c+164,4092);
    if(s->bank){
        for(unsigned i=0;i<(s->segments+54)/55;i++)set_msb(c+192,i);
        set_msb(c+256,0);
    }
    p32(c+4092,crc32(MAGIC,c,4092));return 0;
}
