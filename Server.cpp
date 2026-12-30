#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <sys/wait.h>
#include <sys/epoll.h>
#include <fcntl.h>

#define PORT 8888
#define BUF_LEN 1024
#define MAX_CONNECTION 1000
pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t lock1 = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t not_empty = PTHREAD_COND_INITIALIZER; 
pthread_cond_t not_empty1 = PTHREAD_COND_INITIALIZER;

//在线用户的fd变量
int online[1000];
char wait_buf[1000][BUF_LEN];
int wait_len[1000];
int conn[MAX_CONNECTION];
int head = 0, tail = 0;

int pool[2];
int fd[2][2];
int epfd;

//子进程调用函数
static void* thr_fn(void* args)
{
    int is_zijincheng = *(int *)args;

    while(1)
    {
        pthread_mutex_lock(&lock);
        //等待队列有连接
        while(head == tail)
        {
            //等待
            pthread_cond_wait(&not_empty, &lock);
        }

        //取出连接
        int connfd = conn[head];
        head = (head + 1) % MAX_CONNECTION;
        pthread_mutex_unlock(&lock);
        printf("connection succeeded!\n");
    
        char rec_buf[BUF_LEN] = {0};
        int ret = read(connfd, rec_buf, BUF_LEN-1);

        if (ret < 0)
        {
            //连接失败
            perror("read failed!\n");
            pthread_mutex_lock(&lock1);
            for(int i = 0;i < 1000;i++)
            {
                if (online[i] == connfd)
                {
                    online[i] = -1;
                    close(connfd);
                    break;
                }
            }
            pthread_mutex_unlock(&lock1);
            continue;
        }
        else if (ret == 0)
        {
            //此时客户端已经断开连接
            printf("disconnect!\n");
            pthread_mutex_lock(&lock1);
            for(int i = 0;i < 1000;i++)
            {
                if (online[i] == connfd)
                {
                    online[i] = -1;
                    close(connfd);
                    break;
                }
            }
            pthread_mutex_unlock(&lock1);
            continue;
        }
        else 
        {
            //模拟网络延迟
            usleep(200000);

            //进程内通信
            printf("recv data: %s\n", rec_buf); 
            pthread_mutex_lock(&lock1);
            for(int i = 0;i < 1000;i++)
            {
                if (online[i] != -1 && online[i] != connfd)
                {
                    write(online[i], rec_buf, ret);
                }
            }
            pthread_mutex_unlock(&lock1);

            //进程间通信
            pthread_mutex_lock(&lock);
            while (pool[0] == -1 && pool[1] == -1)
            {
                //等待
                pthread_cond_wait(&not_empty1, &lock);
            }

            int i;
            //借用连接
            for(i = 0;i < 2;i++)
            {
                if(pool[i] != -1)
                {
                    pool[i] = -1;
                    break;
                }
            }
            pthread_mutex_unlock(&lock);

            write(fd[i][is_zijincheng], rec_buf, ret);

            pthread_mutex_lock(&lock);
            pool[i] = fd[i][is_zijincheng];
            pthread_cond_signal(&not_empty1);
            pthread_mutex_unlock(&lock);

            //恢复通知
            struct epoll_event ev;
            ev.events = EPOLLIN | EPOLLONESHOT;
            ev.data.fd = connfd;
            epoll_ctl(epfd, EPOLL_CTL_MOD, connfd, &ev);
        }
    }
   
    return NULL;
}

//专门负责收信息广播的线程
static void* broadcast(void* args)
{
    int connfd = *(int *)args;

    while(1)
    {
        char rec_buf[BUF_LEN];
        int ret = read(connfd, rec_buf, BUF_LEN);
        if(ret > 0)
        {
            pthread_mutex_lock(&lock1);
            for(int i = 0;i < 1000;i++)
            {
                if (online[i] != -1)
                {
                    write(online[i], rec_buf, ret);
                }
            }
            pthread_mutex_unlock(&lock1);
        }
    }
    return NULL;
}

//设置标志位
static void set_fl(int fd, int flags)
{
    int val;
    if ((val = fcntl(fd, F_GETFL, 0)) < 0)
    {
        perror("fcntl F_GETFL error");
        return;
    }

    val |= flags;               

    if (fcntl(fd, F_SETFL, val) < 0)
        perror("fcntl F_SETFL error");
}

int main(void)
{
    int sockfd;
    
    //建立连接
    for(int i = 0;i < 2;i++) socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fd[i]);


    struct sockaddr_in serv_addr;
 
    //创建TCP套接字
    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0)
    {
        perror("sock failed");
    } 

    //设置为非阻塞模式
    set_fl(sockfd, O_NONBLOCK);
 
    //填充服务端地址结构体
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(PORT);
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);
 
    //绑定端口IP
    bind(sockfd, (struct sockaddr *)&serv_addr, sizeof(serv_addr));

    //开启监听
    listen(sockfd, 5);
    printf("Server start success, listen port: %d\n", PORT);

    //创建子进程,与此同时直接fork 2个子进程
    pid_t pid[2];
    int is_zijincheng = -1;

    //此时没有在线用户，置为-1
    for (int i = 0;i < 1000;i++) online[i] = -1;
    for (int i = 0;i < 2;i++)
    {
        pid[i] = fork();
        if(pid[i] < 0)
        {
            perror("fork");
            break;
        }

        if(pid[i] == 0)
        {
            //子进程不再产生新的进程，直接退出
            is_zijincheng = i;
            break;
        }
    }
    
    //每个进程分别建立连接
    if(is_zijincheng != -1)
    {
        //建立连接池
        for(int i = 0;i < 2;i++)  pool[i] = fd[i][is_zijincheng];

        //创建监听管理器    
        struct epoll_event events[5];
        epfd = epoll_create1(0);
        struct epoll_event ev;
        ev.events = EPOLLIN;
        ev.data.fd = sockfd;
        epoll_ctl(epfd, EPOLL_CTL_ADD, sockfd, &ev);
        
        //开启多个线程
        pthread_t tid[4];
        pthread_create(&tid[0], NULL, thr_fn, &is_zijincheng);
        pthread_create(&tid[1], NULL, thr_fn, &is_zijincheng);
        pthread_create(&tid[2], NULL, broadcast, &fd[0][is_zijincheng]);
        pthread_create(&tid[3], NULL, broadcast, &fd[1][is_zijincheng]);
        
        while(1)
        {
            int n = epoll_wait(epfd, events, 5, -1);
            struct sockaddr_in client_addr;
            socklen_t client_len = sizeof(client_addr); 
            for (int i = 0;i < n;i++)
            {
                //接受新客户端的连接
                if(events[i].data.fd == sockfd)
                {
                    ev.data.fd = accept(sockfd, (struct sockaddr *)&client_addr, &client_len);
                    if(ev.data.fd < 0) continue;

                    set_fl(ev.data.fd, O_NONBLOCK);
                    ev.events = EPOLLIN | EPOLLONESHOT;
                    epoll_ctl(epfd, EPOLL_CTL_ADD, ev.data.fd, &ev);
                    //更新在线用户表
                    pthread_mutex_lock(&lock1);
                    for (int j = 0;j < 1000;j++)
                    {
                        if (online[j] == -1)
                        {
                            online[j] = ev.data.fd;
                            break;
                        }
                    }
                    pthread_mutex_unlock(&lock1);
                }
                //接受客户端的消息
                else 
                {
                    pthread_mutex_lock(&lock);
                    conn[tail] = events[i].data.fd;
                    tail = (tail + 1) % MAX_CONNECTION;
                    pthread_cond_signal(&not_empty);
                    pthread_mutex_unlock(&lock);
                }
            }
        }

        //结束线程
        pthread_join(tid[0], NULL);
        pthread_join(tid[1], NULL);
        pthread_join(tid[2], NULL);
        pthread_join(tid[3], NULL);
    }


    //结束子进程
    for(int i = 0;i < 2;i++)
    if (pid[i] == 0)
    {
        _exit(0);
    }

    int status = 0;
    for (int i = 0;i < 2;i++)
    if (waitpid(pid[i], &status, 0) < 0) 
    {  
        perror("waitpid");
        return 1;
    }

    return 0;
}