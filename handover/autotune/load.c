// load N SECONDS NICE: N busy threads; prints how much work they got done
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
static volatile int stop, end; static void on(int s){(void)s;end=1;} static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double duty=1; static void* w(void* p){unsigned long n=0;unsigned x=1;double t=now();while(!stop){if(duty<1&&now()-t>0.01*duty){usleep(10000*(1-duty));t=now();}for(int i=0;i<100000;i++)x=x*1664525u+1013904223u;__asm__ volatile(""::"r"(x));n++;}*(unsigned long*)p=n;return 0;}
int main(int c,char**v){int n=atoi(v[1]);double s=atof(v[2]);if(c>3)nice(atoi(v[3]));if(c>4)duty=atof(v[4]);pthread_t t[64];unsigned long k[64],a=0;signal(SIGTERM,on);double b=now();for(int i=0;i<n;i++)pthread_create(t+i,0,w,k+i);while(!end&&now()-b<s)usleep(5000);double e=now()-b;stop=1;for(int i=0;i<n;i++){pthread_join(t[i],0);a+=k[i];}printf("%.0f\n",a/e/n);}
