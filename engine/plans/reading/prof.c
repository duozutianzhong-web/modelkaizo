// samples where the threads compute: every 5 ms of processor time the address, written at the end
#define _GNU_SOURCE
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>
#include <stdio.h>
#include <stdlib.h>
#include <link.h>
static unsigned long at[1<<20]; static int n; static unsigned long base;
static void hit(int s,siginfo_t*i,void*u){ int k=__sync_fetch_and_add(&n,1); if(k<(1<<20)) at[k]=((ucontext_t*)u)->uc_mcontext.gregs[REG_RIP]; }
static int first(struct dl_phdr_info*i,size_t z,void*d){ base=i->dlpi_addr; return 1; }
__attribute__((constructor)) static void go(){ if(!getenv("PROF_OUT")) return; dl_iterate_phdr(first,0); struct sigaction a={0}; a.sa_sigaction=hit; a.sa_flags=SA_SIGINFO|SA_RESTART; sigaction(SIGPROF,&a,0); struct itimerval t={{0,5000},{0,5000}}; setitimer(ITIMER_PROF,&t,0); }
__attribute__((destructor)) static void end(){ const char*o=getenv("PROF_OUT"); if(!o)return; struct itimerval t={{0,0},{0,0}}; setitimer(ITIMER_PROF,&t,0); FILE*f=fopen(o,"w"); for(int k=0;k<n&&k<(1<<20);k++) fprintf(f,"%lx\n",at[k]-base); fclose(f); }
