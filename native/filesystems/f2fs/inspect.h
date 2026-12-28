/* SPDX-License-Identifier: GPL-3.0-or-later */
static int legal(const char *name,unsigned n)
{
    if(!n||n>NAME_LIMIT||(n==1&&name[0]=='.')||
       (n==2&&name[0]=='.'&&name[1]=='.'))return 0;
    for(unsigned i=0;i<n;i++)if(name[i]<32||name[i]>126||name[i]=='/')return 0;
    return 1;
}
static int add_run(File *f,unsigned b,unsigned n)
{
    if(!n)return 0;
    if(f->count){
        Run *last=f->run+f->count-1;
        if(last->at+last->n==b){last->n+=n;return 0;}
    }
    if(f->count>=RUNS)return IFS_FS_NO_SPACE;
    f->run[f->count++]=(Run){b,n};return 0;
}
static int decode_state(Volume *v,State *s)
{
    int rc=geometry(v,s);if(rc)return rc;
    if(v->main!=MAIN||v->segments!=s->segments||
       (v->active_cp!=CP&&v->active_cp!=CP+SEG))return IFS_FS_UNSUPPORTED;
    uint8_t page[B],root[B];rc=disk_block(v,0,page);if(rc)return rc;
    s->sector_log=le32(page+1032);
    copy_bytes(s->uuid,page+1132,16);copy_bytes(s->label,page+1148,sizeof(s->label));
    s->bank=v->active_cp==CP+SEG;s->version=v->version;
    superblock(s,page);
    rc=page_io(v,0,page,1);if(!rc)rc=page_io(v,1,page,1);if(rc)return rc;
    rc=inode(v,3,root);if(rc)return rc;
    s->created=le32(root+32);
    if(le64(root+16)!=B||root[3]||le32(root+360)!=MAIN+(6+s->bank)*SEG)
        return IFS_FS_UNSUPPORTED;
    for(unsigned k=0;k<=FILES;k++){
        Find find={.index=k};rc=directory(v,root,&find);
        if(rc==IFS_FS_END)break;
        if(rc)return rc;
        if(k==FILES||find.id<4||find.id>=NIDS||
           !legal(find.found,find.found_length))return IFS_FS_UNSUPPORTED;
        File *f=s->file+k;f->nid[0]=(uint16_t)find.id;
        if(f->len)return IFS_FS_CORRUPT;
        for(unsigned j=0;j<FILES;j++)if(s->file[j].len==find.found_length&&
            equal((const uint8_t *)s->file[j].name,(const uint8_t *)find.found,find.found_length))
            return IFS_FS_CORRUPT;
        f->len=find.found_length;copy_bytes(f->name,find.found,f->len+1);
        rc=inode(v,find.id,page);if(rc)return rc;
        if(le16(page)!=0100644||le64(page+16)>MAX_DATA*B||page[3])return IFS_FS_UNSUPPORTED;
        f->size=le32(page+16);f->stamp=le32(page+32);
        unsigned d=dnodes(blocks(f->size));
        for(unsigned j=0;j<d&&j<2;j++){
            unsigned id=le32(page+4052+4*j);
            if(id<4||id>=NIDS)return IFS_FS_CORRUPT;
            f->nid[1+j]=(uint16_t)id;
        }
        if(d>2){
            unsigned indirect=le32(page+4060);
            if(indirect<4||indirect>=NIDS)return IFS_FS_CORRUPT;
            f->nid[3]=(uint16_t)indirect;
            uint8_t parents[B];
            rc=node(v,indirect,find.id,parents);if(rc)return rc;
            for(unsigned j=2;j<d;j++){
                unsigned id=le32(parents+4*(j-2));
                if(id<4||id>=NIDS)return IFS_FS_CORRUPT;
                f->nid[node_offset(j)]=(uint16_t)id;
            }
        }
        Window w={.key=0};
        for(unsigned j=0;j<blocks(f->size);j++){
            unsigned b;rc=address_at(v,page,j,&b,&w);if(rc)return rc;
            if(b<FIRST||b>=s->end)return IFS_FS_CORRUPT;
            rc=add_run(f,b,1);if(rc)return rc;
        }
    }
    return 0;
}
/* Regenerate every live pointer, summary owner, checkpoint count and
 * table from the decoded namespace. Refuse any noncanonical medium
 * before a write. The general read path remains independent of this
 * narrower writable subset. */
static int inspect(Volume *v,State *s)
{
    int rc=decode_state(v,s);if(rc)return rc;
    rc=node_table(s,0);if(rc)return rc;
    Image *m=reserve(v,sizeof(*m));if(!m)return IFS_FS_NO_MEMORY;
    rc=describe(s,m);
    if(!rc)rc=page_io(v,v->active_cp,m->cp,1);
    if(!rc)rc=page_io(v,v->active_cp+7,m->cp,1);
    if(!rc)rc=current_summaries(v,v->active_cp,1);
    if(!rc)rc=records(v,s,m,1);
    if(!rc)rc=summaries(v,s,1);
    if(!rc){
        uint8_t empty[B];clear_bytes(empty,B);
        for(unsigned j=1;j<SEG&&!rc;j++)rc=page_io(v,NAT+j,empty,1);
        for(unsigned j=(s->segments+54)/55;j<SEG&&!rc;j++)rc=page_io(v,SIT+j,empty,1);
    }
    release(v,m);return rc;
}
static atomic_flag opening=ATOMIC_FLAG_INIT;
static int conflict(int writer)
{
    int busy=0;
    ifs_fs_session_lock_v2(&sessions.guard);
    for(IfsFsSessionLinkV2 *l=sessions.head;l;l=l->next){
        Volume *v=l->volume;
        if(writer||!(v->h->capabilities&IFS_FS_HOST_READ_ONLY)){busy=1;break;}
    }
    ifs_fs_session_unlock_v2(&sessions.guard);
    return busy;
}
static int mount_volume(const IfsFsHostRuntimeV2 *h,void **out,IfsFsVolumeInfoV2 *info)
{
    if(!out||!info||info->structure_bytes<sizeof(*info)||!ifs_fs_host_v2_valid(h))
        return IFS_FS_INVALID;
    *out=NULL;
    if(atomic_flag_test_and_set(&opening))return IFS_FS_BUSY;
    int writer=!(h->capabilities&IFS_FS_HOST_READ_ONLY);
    int shared=!(h->capabilities&IFS_FS_HOST_EXCLUSIVE);
    void *raw=NULL;
    int rc=conflict(writer)?IFS_FS_BUSY:load_volume(h,&raw,info);
    Volume *v=raw;
    if(!rc&&(writer||shared)){
        v->state=reserve(v,sizeof(State));
        if(!v->state)rc=IFS_FS_NO_MEMORY;
        else{
            rc=inspect(v,v->state);
            if(shared&&rc&&rc!=IFS_FS_NO_MEMORY&&rc!=IFS_FS_IO_ERROR)rc=IFS_FS_ACCESS;
        }
    }
    if(!rc)rc=ifs_fs_session_publish_v2(&sessions,&v->session,v,out);
    if(rc&&v)destroy(v);
    atomic_flag_clear(&opening);return rc;
}
static int format_volume(const IfsFsHostRuntimeV2 *h,uint32_t variant,const char *label,uint32_t flags)
{
    if(atomic_flag_test_and_set(&opening))return IFS_FS_BUSY;
    int rc=conflict(1)?IFS_FS_BUSY:format_impl(h,variant,label,flags);
    atomic_flag_clear(&opening);return rc;
}
static int check_impl(Volume *v,uint32_t flags,uint64_t *errors)
{
    if(!errors||flags)return IFS_FS_INVALID;
    *errors=0;
    IfsFsVolumeInfoV2 info={.structure_bytes=sizeof(info)};
    void *raw=NULL;int rc=load_volume(v->h,&raw,&info);
    if(!rc){
        Volume *fresh=raw;State *s=reserve(v,sizeof(*s));
        if(!s)rc=IFS_FS_NO_MEMORY;
        else if(fresh->dirty||fresh->version!=v->version)rc=IFS_FS_CORRUPT;
        else rc=inspect(fresh,s);
        release(v,s);destroy(fresh);
    }
    if(rc==IFS_FS_CORRUPT)*errors=1;
    return rc;
}
#define SESSION_CALL(name,args,call) static int name args{ \
    void *raw; int rc=ifs_fs_session_lookup_v2(&sessions,h,0,&raw); \
    if(rc)return rc; \
    Volume *v=raw;rc=(call);ifs_fs_session_return_v2(&sessions,&v->session);return rc;}
SESSION_CALL(check_volume,(void*h,uint32_t flags,uint64_t*n),check_impl(v,flags,n))
