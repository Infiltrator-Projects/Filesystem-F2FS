/* SPDX-License-Identifier: GPL-3.0-or-later */
static void footer(const State *s,const Image *m,uint8_t *p,unsigned id,unsigned owner,unsigned offset)
{
    p32(p+4072,id);p32(p+4076,owner);
    p32(p+4080,(offset<<3)|(owner==3?0:1));
    p64(p+4084,s->version);p32(p+4092,m->nodes_at+id-2);
}
static int records(const Volume *v,const State *s,const Image *m,int verify)
{
    uint8_t page[B];int rc;
    root_page(s,page);
    rc=page_io(v,m->data,page,verify);if(rc)return rc;
    for(unsigned k=0;k<=FILES;k++){
        const File *f=k?s->file+k-1:NULL;if(f&&!f->len)continue;
        unsigned id=f?f->nid[0]:3,n=f?blocks(f->size):1,d=dnodes(n);
        clear_bytes(page,B);
        p16(page,f?0100644:0040755);p32(page+12,f?1:2);p64(page+16,f?f->size:B);
        p64(page+24,1+n+d+(d>2));
        unsigned stamp=f?f->stamp:s->created;
        for(unsigned j=0;j<3;j++)p64(page+32+j*8,stamp);
        if(!f){p32(page+72,1);p32(page+360,m->data);}
        else{
            p32(page+84,3);p32(page+88,f->len);copy_bytes(page+92,f->name,f->len);
            for(unsigned j=0;j<n&&j<923;j++)p32(page+360+j*4,ptr_at(f,j));
            for(unsigned j=0;j<d&&j<2;j++)p32(page+4052+4*j,dnid(f,j));
            if(d>2)p32(page+4060,f->nid[3]);
        }
        footer(s,m,page,id,id,0);
        rc=page_io(v,m->nodes_at+id-3,page,verify);if(rc)return rc;
        if(d>2){
            clear_bytes(page,B);
            for(unsigned j=2;j<d;j++)p32(page+(j-2)*4,dnid(f,j));
            footer(s,m,page,f->nid[3],id,3);
            rc=page_io(v,m->nodes_at+f->nid[3]-3,page,verify);if(rc)return rc;
        }
        for(unsigned j=0;j<d;j++){
            unsigned start=923+j*1018,nid=dnid(f,j);
            clear_bytes(page,B);
            for(unsigned a=0;a<1018&&start+a<n;a++)p32(page+4*a,ptr_at(f,start+a));
            footer(s,m,page,nid,id,node_offset(j));
            rc=page_io(v,m->nodes_at+nid-3,page,verify);if(rc)return rc;
        }
    }
    rc=page_io(v,SSA+6+m->bank,m->root,verify);if(rc)return rc;
    rc=page_io(v,SSA+8+m->bank,m->nodes,verify);if(rc)return rc;
    rc=page_io(v,NAT+m->bank*SEG,m->nat,verify);if(rc)return rc;
    for(unsigned j=0;j<(s->segments+54)/55;j++){
        rc=page_io(v,SIT+m->bank*SEG+j,m->sit[j],verify);if(rc)return rc;
    }
    return 0;
}
/* Replace only the entries belonging to newly allocated blocks. Entries
 * for the previous generation stay intact until its checkpoint retires. */
static int summaries(const Volume *v,const State *s,int verify)
{
    uint8_t page[B];
    for(unsigned i=0;i<FILES;i++){
        const File *f=s->file+i;unsigned logical=0,id=f->nid[0];
        for(unsigned j=0;j<f->count;j++){
            unsigned b=f->run[j].at,left=f->run[j].n;
            while(left){
                unsigned seg=(b-MAIN)/SEG,off=b%SEG,n=SEG-off;if(n>left)n=left;
                int rc=disk_block(v,SSA+seg,page);if(rc)return rc;
                int changed=page[4091]!=0;page[4091]=0;
                for(unsigned k=0;k<n;k++,logical++){
                    uint8_t *p=page+7*(off+k);
                    unsigned node_id=logical<923?id:dnid(f,(logical-923)/1018);
                    unsigned slot=logical<923?logical:(logical-923)%1018;
                    if(le32(p)!=node_id||p[4]||le16(p+5)!=slot){
                        changed=1;p32(p,node_id);p[4]=0;p16(p+5,slot);
                    }
                }
                if(changed){
                    if(verify)return IFS_FS_CORRUPT;
                    rc=page_io(v,SSA+seg,page,0);if(rc)return rc;
                }
                b+=n;left-=n;
            }
        }
    }
    return 0;
}
static int current_summaries(const Volume *v,unsigned cp,int verify)
{
    uint8_t page[B];clear_bytes(page,B);
    for(unsigned j=0;j<6;j++){
        page[4091]=(uint8_t)(j>=3);
        int rc=page_io(v,cp+1+j,page,verify);if(rc)return rc;
    }
    return 0;
}
static void refresh(Volume *v,Image *m)
{
    v->user=le64(m->cp+8);v->valid=m->valid;v->version=le64(m->cp);
    v->active_cp=CP+m->bank*SEG;copy_bytes(v->cp,m->cp,B);
    if(!v->maps)return;
    for(unsigned j=0;j<v->segments;j++){
        uint8_t *src=sit_entry(m,j),*dst=v->maps+j*65;
        copy_bytes(dst,src+2,64);dst[64]=(uint8_t)(le16(src)>>10);
    }
}
/* A mismatched checkpoint pair cannot be selected by the reader. The
 * old pack remains valid throughout. Publish the matching footer only
 * after payload, shadow tables, reverse ownership and summaries persist. */
static int commit_state(Volume *v,State *s)
{
    Image *m=reserve(v,sizeof(*m));if(!m)return IFS_FS_NO_MEMORY;
    unsigned cp=CP+SEG*s->bank;
    int rc=describe(s,m);
    if(rc){release(v,m);return rc;}
    v->dirty=2;
    rc=page_io(v,cp,m->cp,0);
    if(!rc)rc=barrier(v);
    if(!rc)rc=records(v,s,m,0);
    if(!rc)rc=summaries(v,s,0);
    if(!rc)rc=barrier(v);
    if(!rc)rc=current_summaries(v,cp,0);
    if(!rc)rc=barrier(v);
    if(!rc)rc=page_io(v,cp+7,m->cp,0);
    if(!rc)rc=barrier(v);
    if(!rc){refresh(v,m);v->dirty=0;}
    release(v,m);return rc;
}
static int format_impl(const IfsFsHostRuntimeV2 *h,uint32_t variant,const char *label,uint32_t flags)
{
    if(!ifs_fs_host_v2_valid(h))return IFS_FS_INVALID;
    if(h->capabilities&IFS_FS_HOST_READ_ONLY)return IFS_FS_ACCESS;
    if(variant!=1||flags)return IFS_FS_UNSUPPORTED;
    Volume v={0};ifs_fs_session_copy_host_v2(&v.runtime,h);v.h=&v.runtime;
    State *s=reserve(&v,sizeof(*s));if(!s)return IFS_FS_NO_MEMORY;
    int rc=geometry(&v,s);if(rc)goto done;
    if(label)for(unsigned i=0;label[i];i++){
        if(i>=31||label[i]<32||label[i]>126){rc=IFS_FS_INVALID;goto done;}
        p16(s->label+i*2,(uint8_t)label[i]);
    }
    rc=ifs_fs_host_random_bytes_v2(h,s->uuid,16);if(rc)goto done;
    s->uuid[6]=(s->uuid[6]&15u)|64u;s->uuid[8]=(s->uuid[8]&63u)|128u;
    s->created=now(&v);
    uint8_t page[B];clear_bytes(page,B);
    rc=raw_write(&v,0,page);if(!rc)rc=raw_write(&v,1,page);
    if(!rc)rc=barrier(&v);
    for(unsigned b=CP;!rc&&b<MAIN;b++)rc=raw_write(&v,b,page);
    for(unsigned i=0;i<6&&!rc;i++)rc=raw_write(&v,MAIN+i*SEG,page);
    s->bank=0;s->version=1;
    if(!rc)rc=commit_state(&v,s);
    s->bank=1;s->version=2;
    if(!rc)rc=commit_state(&v,s);
    superblock(s,page);
    if(!rc)rc=page_io(&v,1,page,0);
    if(!rc)rc=barrier(&v);
    if(!rc)rc=page_io(&v,0,page,0);
    if(!rc)rc=barrier(&v);
    if(!rc){uint32_t found=0;rc=identify(h,&found);}
done:
    release(&v,s);return rc;
}
static int profile(IfsFsFormatProfileV2 *p)
{
    if(!p||p->structure_bytes<sizeof(*p))return IFS_FS_INVALID;
    *p=(IfsFsFormatProfileV2){.structure_bytes=sizeof(*p),
        .flags=IFS_FS_FORMAT_ACCEPTS_LABEL|IFS_FS_FORMAT_REQUIRE_CHECK,
        .format_variant=1,.probe_variant=1,.exact_block_bytes=B,
        .layout=IFS_FS_LAYOUT_MULTI_EXTENT,.minimum_bytes=128u<<20,
        .recommended_bytes=256u<<20,.maximum_bytes=UINT64_C(2)<<30};
    return 0;
}
static const IfsFsFormatProfileOpsV2 format_ops={
    .header={2,sizeof(format_ops),IFS_FS_GROUP_FORMAT_PROFILE,0,IFS_FS_FORMAT_PROFILE_DEFAULT},
    .get_default=profile};
