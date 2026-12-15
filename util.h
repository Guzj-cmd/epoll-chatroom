static void err_sys(const char *msg);
/**
fd = open(path, O_RDONLY);
if (fd < 0)
    err_sys("open failed");
**/

static void set_fl(int fd, int flags);
