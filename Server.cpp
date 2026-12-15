#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <sys/wait.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/epoll.h>
#include <fcntl.h>
#include <time.h>


#define PORT 8888
#define BUF_LEN 1024
#define MAX_CONNECTION 1000
pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t lock1 = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t not_empty = PTHREAD_COND_INITIALIZER; 
//在线用户的fd变量
int online[1000];
char wait_buf[1000][BUF_LEN];
int wait_len[1000];
int conn[MAX_CONNECTION];
int head = 0, tail = 0;
int qid;

//系统消息队列
struct message{
    long type;
    char comm_buf[BUF_LEN];
};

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
        int connfd = conn[head++];
        pthread_mutex_unlock(&lock);
        printf("connection succeeded!\n");
    
        char recv_buf[BUF_LEN] = {0};
        int ret = read(connfd, recv_buf, BUF_LEN-1);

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
            break;
        }
        else if (ret == 0)
        {
            //此时客户端已经断开连接，则退出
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
            break;
        }
        else 
        {
            //进程内通信
            printf("recv data: %s\n", recv_buf); 
            pthread_mutex_lock(&lock1);
            for(int i = 0;i < 1000;i++)
            {
                if (online[i] != -1 && online[i] != connfd)
                {
                    write(online[i], recv_buf, ret);
                }
            }
            pthread_mutex_unlock(&lock1);

            //进程间通信
            struct message m;
            m.type = 2 - is_zijincheng;
            strcpy(m.comm_buf, recv_buf);
            msgsnd(qid, &m, ret+1, 0);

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
    int is_zijincheng = *(int *)args;

    while(1)
    {
        //先在队列中寻找需要发送的消息
        struct message a;
        if (msgrcv(qid, &a, sizeof(a.comm_buf), is_zijincheng+1, 0) <0)
        {
            perror("recv failed!");
        }
        else 
        {
            pthread_mutex_lock(&lock1);
            for(int i = 0;i < 1000;i++)
            {
                if (online[i] != -1)
                {
                    write(online[i], a.comm_buf, strlen(a.comm_buf));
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
    //创建队列
    qid = msgget(IPC_PRIVATE, 0600);
    struct sockaddr_in serv_addr;
 
    //创建TCP套接字
    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0)
    {
        perror("sock failed");
    } 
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

    //创建子进程,与此同时直接fork 100个子进程
    pid_t pid[2];
    int is_zijincheng = -1;

    //此时没有在线用户，置为-1
    for (int i = 0;i < 1000;i++) online[i] = -1;
    for(int i = 0;i < 2;i++)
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
        //创建监听管理器    
        struct epoll_event events[5];
        epfd = epoll_create1(0);
        struct epoll_event ev;
        ev.events = EPOLLIN;
        ev.data.fd = sockfd;
        epoll_ctl(epfd, EPOLL_CTL_ADD, sockfd, &ev);
        
        //开启多个线程
        pthread_t tid[3];
        pthread_create(&tid[0], NULL, thr_fn, &is_zijincheng);
        pthread_create(&tid[1], NULL, thr_fn, &is_zijincheng);
        pthread_create(&tid[2], NULL, broadcast, &is_zijincheng);

        //设置计时器
        time_t shangcizaixian[1000];
        for(int i=0;i<1000;i++) shangcizaixian[i] = 0;
        while(1)
        {
            //首先检查在线用户30s内是否发送消息，若没有发送消息则判断下线
            for (int i = 0;i < 1000;i++)
            {
                if(online[i] != -1 && (time(NULL) - shangcizaixian[i]) >30)
                {
                    close(online[i]);
                    online[i] = -1;
                    shangcizaixian[i] = 0;
                }
            }
            int n = epoll_wait(epfd, events, 5, 10000);
            struct sockaddr_in client_addr;
            socklen_t client_len = sizeof(client_addr); 
            for (int i = 0;i < n;i++)
            {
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
                            shangcizaixian[j] = time(NULL);
                            break;
                        }
                    }
                    pthread_mutex_unlock(&lock1);
                }
                else 
                {
                    pthread_mutex_lock(&lock);
                    conn[tail++] = events[i].data.fd;
                    for(int j = 0;j<1000;j++)
                    {
                        if(online[j] == events[i].data.fd)
                        {
                            shangcizaixian[j] = time(NULL);
                            break;
                        }
                    }
                    pthread_cond_signal(&not_empty);
                    pthread_mutex_unlock(&lock);
                }
            }
        }

        //结束线程
        pthread_join(tid[0], NULL);
        pthread_join(tid[1], NULL);
        pthread_join(tid[2], NULL);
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