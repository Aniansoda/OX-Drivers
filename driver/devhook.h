#ifndef _OX_DEVHOOK_H_
#define _OX_DEVHOOK_H_

#define OX_HOOK_PATH "/dev/null"

#define OX_MMAP_MAGIC_OFFSET 0x4F580000UL

int ox_devhook_install(void);
void ox_devhook_remove(void);

#endif