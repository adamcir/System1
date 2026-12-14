/* Run the real portable pager and swap manager with small mock RAM and disks. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "user_vm_core.h"
#include "mm_core.h"
#include "swap_core.h"
#include "block_core.h"
#include "posix_errno.h"

#define RAM_PAGES 20u
#define PAGES 24u
#define DISK_PAGES 64u
#define BASE USER_VM_BASE
#define STEP 4096u

static unsigned char ram[RAM_PAGES][STEP] __attribute__((aligned(STEP)));
static unsigned char occupied[RAM_PAGES];
static unsigned char disks[2][(DISK_PAGES*8u+1u)*512u];
static unsigned close_count;
typedef struct { uintptr_t addr, phys; unsigned flags; } mapping_t;
typedef struct { mapping_t pages[128]; unsigned count; } space_t;

void* kmalloc_core(uint32_t size) { return calloc(1,size); }
void kfree_core(void* ptr) { free(ptr); }
void* mm_core_alloc_page(void) {
    for (unsigned i=0;i<RAM_PAGES;++i)
        if (!occupied[i]) { occupied[i]=1; return ram[i]; }
    return 0;
}
void mm_core_free_page(void* ptr) {
    for (unsigned i=0;i<RAM_PAGES;++i)
        if (ptr==ram[i]) { assert(occupied[i]); occupied[i]=0; return; }
    assert(!"invalid frame");
}
void mm_core_get_stats(mm_stats_t* s) {
    memset(s,0,sizeof(*s)); s->total_pages=RAM_PAGES;
    for (unsigned i=0;i<RAM_PAGES;++i) s->used_pages+=occupied[i];
    s->free_pages=RAM_PAGES-s->used_pages;
}
paging_space_t paging_space_create(void) { return (paging_space_t)calloc(1,sizeof(space_t)); }
void paging_space_destroy(paging_space_t s) { free((void*)s); }
static mapping_t* mapping(paging_space_t s,uintptr_t addr,int create) {
    space_t* t=(space_t*)s;
    for (unsigned i=0;i<t->count;++i) if(t->pages[i].addr==addr)return &t->pages[i];
    if(!create)return 0;
    assert(t->count<128);
    t->pages[t->count].addr=addr;
    return &t->pages[t->count++];
}
int paging_space_map(paging_space_t s,uintptr_t a,uintptr_t p,unsigned flags) {
    mapping_t* m=mapping(s,a,1); m->phys=p;m->flags=flags;return 0;
}
void paging_space_unmap(paging_space_t s,uintptr_t a) {
    mapping_t* m=mapping(s,a,0); if(m)m->phys=0;
}
int sprg_core_read_image(uint32_t node,uint64_t offset,void* dest,uint32_t size) {
    (void)node;(void)offset;memset(dest,0x5a,size);return SPRG_OK;
}
void sprg_core_close_image(uint32_t node) { (void)node;++close_count; }
static int read_disk(block_device_t* d,uint32_t l,uint32_t n,void* out) {
    memcpy(out,(char*)d->ctx+l*512u,n*512u);return FS_OK;
}
static int write_disk(block_device_t* d,uint32_t l,uint32_t n,const void* in) {
    memcpy((char*)d->ctx+l*512u,in,n*512u);return FS_OK;
}
int swap_storage_lookup(const char* name,block_device_t** out,uint32_t* start,uint32_t* count) {
    static block_device_t dev[2]={
        {512,DISK_PAGES*8u+1u,disks[0],read_disk,write_disk},
        {512,DISK_PAGES*8u+1u,disks[1],read_disk,write_disk}};
    if(!strcmp(name,"a"))*out=&dev[0];
    else if(!strcmp(name,"b"))*out=&dev[1];
    else return -POSIX_ENOENT;
    *start=1;*count=DISK_PAGES;return 0;
}
static unsigned char* address(user_vm_t* vm,unsigned n,unsigned access) {
    uintptr_t addr=BASE+n*STEP;
    assert(user_vm_prepare(vm,addr,1,access));
    mapping_t* m=mapping(user_vm_space(vm),addr,0);
    assert(m&&m->phys);
    if(access&PAGING_USER_WRITE)assert(m->flags&PAGING_USER_WRITE);
    return (unsigned char*)m->phys;
}
int main(void) {
    sprg_image_t image;
    uint32_t total,used;
    mm_stats_t st;
    memset(&image,0,sizeof(image));
    image.version=SPRG_VERSION_V2;image.segment_count=2;
    image.segments[0].vaddr=BASE;image.segments[0].memsz=PAGES*STEP;
    image.segments[0].flags=SPRG_FLAG_R|SPRG_FLAG_W;
    image.segments[1].vaddr=BASE+PAGES*STEP;image.segments[1].memsz=STEP;
    image.segments[1].filesz=STEP;image.segments[1].flags=SPRG_FLAG_R|SPRG_FLAG_X;
    assert(swap_enable_area("a")==0);
    user_vm_t* vm=user_vm_create(&image,1);assert(vm);
    assert(*address(vm,PAGES,PAGING_USER_EXEC)==0x5a);
    user_vm_begin_syscall(vm);
    unsigned char* pinned=address(vm,0,PAGING_USER_WRITE);*pinned=1;
    for(unsigned i=1;i<PAGES;++i) {
        /* Simulate user faults outside the pinned syscall's VM by
           releasing the pin on the new page after checking the first. */
        user_vm_end_syscall(vm);
        user_vm_begin_syscall(vm);
        pinned=address(vm,0,0);
        *address(vm,i,PAGING_USER_WRITE)=(unsigned char)(i+1);
        assert(*pinned==1);
    }
    user_vm_end_syscall(vm);
    assert(swap_area_stats("a",&total,&used)==0&&used>0);
    assert(swap_redirect_area("a","b",user_vm_move_swap)==0);
    assert(swap_area_stats("a",&total,&used)==-POSIX_ENOENT);
    assert(swap_area_stats("b",&total,&used)==0&&used>0);
    user_vm_t* child=user_vm_clone(vm);assert(child);
    for(unsigned i=0;i<PAGES;++i) assert(*address(child,i,0)==i+1);
    *address(child,0,PAGING_USER_WRITE)=0x99;
    assert(*address(vm,0,0)==1);
    assert(*address(child,0,0)==0x99);
    assert(*address(vm,PAGES,PAGING_USER_EXEC)==0x5a);
    assert(swap_disable_area("b",user_vm_move_swap)==-POSIX_ENOSPC);
    assert(swap_area_stats("b",&total,&used)==0&&used>0);
    for(unsigned i=0;i<PAGES;++i) assert(*address(vm,i,0)==i+1);
    user_vm_destroy(child);user_vm_destroy(vm);
    assert(close_count==1);
    assert(swap_area_stats("b",&total,&used)==0&&used==0);
    assert(swap_disable_area("b",user_vm_move_swap)==0);
    mm_core_get_stats(&st);assert(st.used_pages==0);
    /* Last-area swapoff restores to RAM when enough space exists. */
    assert(swap_enable_area("a")==0);
    vm=user_vm_create(&image,2);assert(vm);
    *address(vm,0,PAGING_USER_WRITE)=0x77;
    user_vm_reserve(RAM_PAGES);
    assert(swap_area_stats("a",&total,&used)==0&&used==1);
    assert(swap_disable_area("a",user_vm_move_swap)==0);
    assert(*address(vm,0,0)==0x77);
    user_vm_destroy(vm);
    mm_core_get_stats(&st);assert(st.used_pages==0);
    return 0;
}
