#include <stdio.h>
#include <unistd.h>

int main(void)
{
    puts("Starting interactive GNU Bash...");
    fflush(stdout);

    char *const argv[] = {
        "/bin/bash",
        "--norc",
        "-i",
        NULL
    };
    char *const envp[] = {
        "PATH=/bin",
        "HOME=/",
        "TERM=vt100",
        NULL
    };

    execve("/bin/bash", argv, envp);
    perror("execve /bin/bash");
    return 1;
}
