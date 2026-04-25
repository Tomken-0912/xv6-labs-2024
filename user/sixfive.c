#include "kernel/types.h"
#include "kernel/fcntl.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if(argc < 2) {
        printf("Usage: sixfive [file]\n");
        exit(1);
    }

    int fd = open(argv[1], O_RDONLY);
    if(fd < 0) {
        printf("open %s failed\n", argv[1]);
        exit(1);
    }

    char c;
    char token[512];
    int len = 0;
    int isnum = 1;

    while(read(fd, &c, 1) > 0) {
        if(strchr(" -\r\t\n./,", c)) {
            // 分隔符號 → token 結束
            if(len > 0 && isnum == 1) {
                token[len] = '\0';
                int n = atoi(token);
                if(n % 5 == 0 || n % 6 == 0)
                    printf("%d\n", n);
            }
            // 重置
            len = 0;
            isnum = 1;
        } else if(c >= '0' && c <= '9') {
            // 數字字元 → 累積
            token[len++] = c;
        } else {
            // 字母或其他 → 污染這個 token
            isnum = 0;
            len++;
        }
    }

    // 檔案結尾也算分隔符號
    if(len > 0 && isnum == 1) {
        token[len] = '\0';
        int n = atoi(token);
        if(n % 5 == 0 || n % 6 == 0)
            printf("%d\n", n);
    }

    close(fd);
    exit(0);
}