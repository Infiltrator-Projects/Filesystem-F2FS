/* SPDX-License-Identifier: GPL-3.0-or-later */
static int file_map(void *handle,const char *path,uint64_t first,IfsFsExtentV2 *out,
                    uint32_t capacity,uint32_t *written)
{
    if(!written)return IFS_FS_INVALID;
    *written=0;
    if(!out||!capacity)return IFS_FS_INVALID;
    void *raw=NULL;int rc=ifs_fs_session_lookup_v2(&sessions,handle,0,&raw);
    if(rc)return rc;
    Volume *v=raw;uint8_t inode_page[B];const char *name;unsigned len;
    rc=resolve(v,path,inode_page,&name,&len);
    if(rc)goto done;
    if((le16(inode_page)&0170000u)!=0100000u){rc=IFS_FS_UNSUPPORTED;goto done;}
    uint64_t size=le64(inode_page+16),at=0,index=0;
    IfsFsExtentV2 run={0};Window window={.key=0};unsigned count=0;
    while(at<size){
        uint32_t b;
        if(v->h->cancelled&&v->h->cancelled(v->h->context)){rc=IFS_FS_BUSY;goto done;}
        rc=address_at(v,inode_page,at/B,&b,&window);if(rc)goto done;
        if(!b){rc=IFS_FS_UNSUPPORTED;goto done;}
        uint64_t phys=(uint64_t)b*B,take=size-at<B?size-at:B;
        if(run.length&&run.physical_offset+run.length==phys)run.length+=take;
        else{
            if(run.length&&index++>=first&&count<capacity)out[count++]=run;
            run=(IfsFsExtentV2){at,phys,take,0,0};
        }
        at+=take;
    }
    if(run.length&&index>=first&&count<capacity)out[count++]=run;
    *written=count;rc=count?0:IFS_FS_END;
done:
    ifs_fs_session_return_v2(&sessions,&v->session);return rc;
}
static const IfsFsDefragOpsV2 defrag_ops={
    .header={2,sizeof(defrag_ops),IFS_FS_GROUP_DEFRAG,0,IFS_FS_DEFRAG_MAP},.map=file_map};
