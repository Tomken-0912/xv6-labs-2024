#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fs.h"

void find(char *path, char *filename) {
    char buf[512], *p; //in order to store file path in user space, we need to use a buffer
    int fd;
    struct dirent de; // directory entry, used to read the content of a directory
    struct stat st;  // file status, used to get the type of a file

    if((fd = open(path, 0)) < 0) {
        fprintf(2, "find: cannot open %s\n", path);
        return;
    }

    if(fstat(fd, &st) < 0) {
        fprintf(2, "find: cannot stat %s\n", path);
        close(fd);
        return;
    }

    switch(st.type) {
    case T_FILE:
        // 直接被呼叫的是檔案的情況
        if(strcmp(path, filename) == 0)
            printf("%s\n", path);
        break;

    case T_DIR:
        if(strlen(path) + 1 + DIRSIZ + 1 > sizeof buf) {
            printf("find: path too long\n");
            break;  // why we need to +1? because we need to add '/' between path and filename, and we also need to add '\0' at the end of the string
        }
        strcpy(buf, path);
        p = buf + strlen(buf);
        *p++ = '/';

        while(read(fd, &de, sizeof(de)) == sizeof(de)) {
            if(de.inum == 0)
                continue;
            if(strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0)
                continue;

            memmove(p, de.name, DIRSIZ);
            p[DIRSIZ] = 0;

            if(stat(buf, &st) < 0) {
                printf("find: cannot stat %s\n", buf);
                continue;
            }

            if(st.type == T_DIR) {
                find(buf, filename);       // 遞迴進子目錄
            } else if(st.type == T_FILE) {
                if(strcmp(de.name, filename) == 0)
                    printf("%s\n", buf);   // 名字符合，印出完整路徑
            }
        }
        break;
    }
    close(fd);
}

int main(int argc, char *argv[]) {
    if(argc < 3) {
        fprintf(2, "Usage: find <dir> <filename>\n");
        exit(1);
    }
    find(argv[1], argv[2]);
    exit(0);
}
























