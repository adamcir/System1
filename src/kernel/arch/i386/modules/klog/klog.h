#ifndef SYSTEM1_I386_KLOG_H
#define SYSTEM1_I386_KLOG_H

__attribute__((noreturn)) void panic(const char* msg);
void klog_info(const char* prefix, const char* msg);
void klog_status(const char* prefix, const char* msg, int code);

#endif
