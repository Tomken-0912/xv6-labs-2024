// kernel types needs to be included before user.h
#include "kernel/types.h"
#include "user/user.h"
// argv save the file name and then the tick and  argc save the number of arguments
int main(int argc ,char *argv[])
{
if(argc<2)
{printf("error sleep <ticks>\n");
exit(1); //exit with error means 1 
}
else 
{  
	sleep (atoi(argv[1]));}
exit(0);
}	 //exit correclty means 0 

