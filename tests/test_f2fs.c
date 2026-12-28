/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <infiltratr/filesystem_module_v2.h>
#include "../Libraries/tests/filesystem_reader_lifetime.h"
#include <assert.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define SIZE (268435456u)
static uint8_t *image;
struct context{int fd,fail;uint32_t sector,allocs;uint64_t bytes;};
static int rd(void *p,uint64_t off,void *out,uint32_t n){
 struct context *c=p;assert(n&&n<=4096u&&!(off%c->sector)&&!(n%c->sector)&&off<=c->bytes&&n<=c->bytes-off);
 if(c->fail)return -1;
 if(c->fd>=0)return pread(c->fd,out,n,(off_t)off)==(ssize_t)n?0:-1;
 memcpy(out,image+off,n);return 0;
}
static void *allocate(void *p,size_t n){struct context*c=p;void *m=malloc(n);if(m)c->allocs++;return m;}
static void release(void *p,void *m){struct context*c=p;assert(m&&c->allocs);c->allocs--;free(m);}
static inline void put16(uint8_t*p,uint32_t n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static inline void put32(uint8_t*p,uint32_t n){put16(p,n);put16(p+2,n>>16);}
static inline void put64(uint8_t*p,uint64_t n){put32(p,(uint32_t)n);put32(p+4,(uint32_t)(n>>32));}
static inline uint32_t crc32(uint32_t c,const uint8_t*p,uint32_t n){
 while(n--){c^=*p++;for(unsigned i=0;i<8u;i++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}return c;
}

static void fixture(void){
 uint8_t *p=image+1024;
 put32(p,0xf2f52010);put32(p+8,9);put32(p+12,3);put32(p+16,12);put32(p+20,9);
 put32(p+24,1);put32(p+28,1);put64(p+36,SIZE/4096);put32(p+44,16);put32(p+48,23);
 uint32_t counts[]={2,2,2,1,16};uint32_t at=512;put32(p+72,at);
 for(unsigned i=0;i<5;i++){put32(p+52+i*4,counts[i]);put32(p+76+i*4,at);at+=counts[i]*512;}
 put32(p+96,3);put32(p+100,1);put32(p+104,2);
 memcpy(image+5120,p,3072);
 p=image+512u*4096u;put64(p,1);put64(p+8,8000);put64(p+16,100);
 put32(p+136,4);put32(p+140,1);put32(p+164,4092);put32(p+4092,crc32(0xf2f52010,p,4092));
 memcpy(p+3*4096,p,4096);
}
static void corrupt(void){image[512u*4096u+4092]^=1;}
static void absent(void){image[1024]=0;image[5120]=0;}

static void expect(const IfsFsCoreOpsV2 *core,IfsFsHostRuntimeV2*h,struct context*c,int want){
 uint32_t v=99;int rc=core->probe(h,&v);
 if(rc!=want)fprintf(stderr,"expected %d got %d at sector %u\n",want,rc,c->sector);
 assert(rc==want&&(!rc?v!=0:v==0)&&!c->allocs);
}
int main(int argc,char **argv){
 assert(argc==2||argc==3||argc==4);void *lib=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);assert(lib);
 IfsFsModuleApiEntryV2 get=(IfsFsModuleApiEntryV2)dlsym(lib,IFS_FS_COMMON_EXPORT_V2);assert(get);
 const IfsFsModuleApiV2*a=get();assert(ifs_fs_api_v2_valid(a,"f2fs"));
 const IfsFsCoreOpsV2*core=(const void*)ifs_fs_group_v2(a,IFS_FS_GROUP_CORE);
 assert(core&&core->mount&&core->read&&core->write&&core->create&&ifs_fs_group_v2(a,IFS_FS_GROUP_DEFRAG));
 struct context c={.fd=-1,.bytes=SIZE};
 if(argc>=3){struct stat st;c.fd=open(argv[2],O_RDONLY);assert(c.fd>=0&&!fstat(c.fd,&st)&&st.st_size>0);c.bytes=(uint64_t)st.st_size;}
 else {image=calloc(1,SIZE);assert(image);}
 IfsFsHostRuntimeV2 h={.abi_version=2,.structure_bytes=sizeof(h),.capabilities=IFS_FS_HOST_READ_ONLY,.volume_bytes=c.bytes,.maximum_transfer_bytes=4096,.context=&c,.read_at=rd,.allocate=allocate,.release=release};
 for(c.sector=512;c.sector<=4096;c.sector*=8){
  h.logical_sector_bytes=h.physical_sector_bytes=c.sector;
  if(argc>=3){
   expect(core,&h,&c,IFS_FS_OK);
   void*v=NULL;IfsFsVolumeInfoV2 info={.structure_bytes=sizeof(info)};
   /* BOOT and image readers share stable read-only media. No write
    * permission follows from a successful read-only mount. */
   assert(core->mount(&h,&v,&info)==IFS_FS_OK&&v);
   assert(core->write(v,"/proof.bin",0,"X",1)==IFS_FS_ACCESS);
   assert(core->unmount(v)==IFS_FS_OK);
   v=NULL;
   h.capabilities|=IFS_FS_HOST_EXCLUSIVE;int rc=core->mount(&h,&v,&info);
   if(rc)fprintf(stderr,"F2FS offline mount: %d\n",rc);
   assert(rc==0&&v&&info.block_bytes==4096&&info.free_bytes>0);
   assert(core->write(v,"/proof.bin",0,"X",1)==IFS_FS_ACCESS);
   check_reader_lifetime(core, &h);
   char name[256];IfsFsEntryV2 e={.structure_bytes=sizeof(e),.name=name,.name_capacity=sizeof(name)};
   assert(core->stat(v,"/",&e)==0&&e.type==IFS_FS_ENTRY_DIRECTORY);
   if(argc==3)assert(core->directory_entry(v,"/",0,&e)==IFS_FS_END);
   else{
    uint8_t expected[33001],actual[33001];int fd=open(argv[3],O_RDONLY);
    assert(fd>=0&&read(fd,expected,sizeof(expected))==(ssize_t)sizeof(expected)&&!close(fd));
    assert(core->stat(v,"/proof.bin",&e)==0&&e.size_bytes==sizeof(expected)&&e.type==IFS_FS_ENTRY_FILE);
    assert(core->read(v,"/proof.bin",0,actual,sizeof(actual))==0&&!memcmp(actual,expected,sizeof(actual)));
    const IfsFsDefragOpsV2 *d=(const void *)ifs_fs_group_v2(a,IFS_FS_GROUP_DEFRAG);
    uint64_t logical=0;
    for(uint64_t index=0;;index++){
     uint32_t used=99;IfsFsExtentV2 e;
     int r=d->map(v,"/proof.bin",index,&e,1,&used);
     if(r==IFS_FS_END){assert(!used&&logical==sizeof expected);break;}
     assert(!r&&used==1&&e.logical_offset==logical&&e.length&&e.length<=sizeof expected-logical);
     assert(pread(c.fd,actual,e.length,(off_t)e.physical_offset)==(ssize_t)e.length);
     assert(!memcmp(actual,expected+logical,e.length));logical+=e.length;
    }
    assert(core->read(v,"/proof.bin",4093,actual,101)==0&&!memcmp(actual,expected+4093,101));
    assert(core->stat(v,"/sub/note.txt",&e)==0&&e.size_bytes==5);
    assert(core->read(v,"/sub/note.txt",0,actual,5)==0&&!memcmp(actual,"hello",5));
    unsigned seen=0;
    for(unsigned k=0;;k++){
     assert(k<3u);int r=core->directory_entry(v,"/",k,&e);
     if(r==IFS_FS_END)break;
     assert(r==0);
     if(!strcmp(name,"proof.bin"))seen|=1;
     else if(!strcmp(name,"sub"))seen|=2;
     else assert(0);
    }
    assert(seen==3);
    assert(core->read(v,"/proof.bin",sizeof(expected),actual,1)==IFS_FS_INVALID);
   }
   assert(core->stat(v,"/absent",&e)==IFS_FS_NOT_FOUND);
   assert(core->unmount(v)==0&&!c.allocs);h.capabilities&=~IFS_FS_HOST_EXCLUSIVE;
   continue;
  }
  memset(image,0,SIZE);fixture();expect(core,&h,&c,IFS_FS_OK);
  c.fail=1;expect(core,&h,&c,IFS_FS_IO_ERROR);c.fail=0;
  corrupt();expect(core,&h,&c,IFS_FS_CORRUPT);
  memset(image,0,SIZE);fixture();absent();expect(core,&h,&c,IFS_FS_NOT_FOUND);
 }
 if(c.fd>=0)assert(!close(c.fd));
 free(image);assert(!dlclose(lib));
 puts("F2FS native recognition, bounded reads and corruption refusal PASS");return 0;
}
