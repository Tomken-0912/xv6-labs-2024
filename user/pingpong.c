#include "kernel/types.h"
#include "kernel/fcntl.h"
#include "user/user.h"
int main(int argc, char *argv[]) {
    // create a child process 
    
    //  trere are two side in the pipe  one is read and the other is write ,parent and child process can communicate with each other through the pipe
    int pipe1[2];//parent process write data to pipe1 and child process read data from pipe1
    int pipe2[2]; //child proces
    char a =  0x41;  //choose a 8 bit number and write it to pipe1 and read it from pipe2
    char buf;
    pipe(pipe1); // parent to child
    pipe(pipe2); // chile to parent 
    
    int pid =fork();// pipe will write data to kernel buffer and read data from kernel buffer
    if(pid < 0) {
        printf("fork error\n");
        exit(1);
    }
    if(pid ==0 ){
        close(pipe1[1]);//close read end of pipe1
        close(pipe2[0]);//close write end of pipe2
        read(pipe1[0],&buf,1);//read data from parent process
        printf("%d: received ping\n",getpid());//get the data from parent process and print it
        write(pipe2[1],&buf,1);//write data to parent process    
        exit(0);
         }   
   //why parent is not 1  ===  
    if(pid >0 ) {
        close(pipe1[0]);
        close(pipe2[1]);
        write(pipe1[1],&a,1);//reference of eig bit number and write it to pipe1
        read(pipe2[0],&buf,1);//read data from child process
        printf("%d: received pong\n",getpid());//get the data from child process and print it
        exit(0); //get the data from child process and print it
     } }          

        
