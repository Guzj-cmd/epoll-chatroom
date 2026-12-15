#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_File_Chooser.H>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sendfile.h>

#define SERVER_IP "127.0.0.1"
#define SERVER_PORT 8888
#define BUF_LEN 1024

//初始化图形界面
Fl_Window win(1000, 1000, "Client");
Fl_Input input(50, 50, 200, 50);
Fl_Browser history(50, 150, 600, 600);
Fl_Button send(50, 300, 60, 30, "Send");
Fl_Button send_file(50, 300, 60, 30, "Send File");

void click_to_talk(Fl_Widget *, void *sockfd)
{
    int fd = *(int *)sockfd;
    if(write(fd, input.value(), strlen(input.value())) > 0)
    {
        history.add(input.value());
        input.value("");
    }
    //发送失败
    else
    {
        history.add("Send failed!");
    }
    
}
//传输文件
void click_to_sendfile(Fl_Widget *, void *sockfd)
{
    int fd = *(int *)sockfd;
    char *path = fl_file_chooser("选择要发送的文件", "*", "", 0);
    //用户点击取消
    if (path == NULL) return;
    int filefd = open(path, O_RDONLY);
    if (filefd < 0)
    {
        perror("No Such File!");
        return;
    }
    struct stat buf;
    if(fstat(filefd, &buf) < 0)
    {
        perror("file error!");
        close(filefd);
        return;
    }
    char s[BUF_LEN];
    sprintf(s, "file name: %s, file size: %lld\n", path, (long long)buf.st_size);
    write(fd, s, strlen(s));
    sendfile(fd, filefd, 0, buf.st_size);
    close(filefd);
}
void receive(int fd, void *)
{
    char recv_buf[BUF_LEN];
    int ret = read(fd, recv_buf, BUF_LEN-1);
    if(ret > 0)
    {
        recv_buf[ret] = '\0';
        //若收到文件类型消息
        if (ret > 11 && strncmp(recv_buf, "file name: ", 11) == 0)
        {
            char file_name[BUF_LEN];
            int i = 11, j = 11;
            while(recv_buf[i] != ',')
            {
                i++;
                if (recv_buf[i] == '/') j = i + 1;
            }
            int k = 0;
            while(j != i)
            {
                file_name[k] = recv_buf[j];
                j++;
                k++;
            }
            i += 13;
            file_name[k] = '\0';
            char file_size[BUF_LEN];
            j = 0;
            while(recv_buf[i] != '\n')
            {
                file_size[j] = recv_buf[i];
                i++;
                j++;
            }
            file_size[j] = '\0';
            char neirong[BUF_LEN];
            j = 0;
            i++;
            int zijieshu = ret - i;
            while(i < ret)
            {
                neirong[j] = recv_buf[i];
                i++;
                j++;
            }
            neirong[j] = '\0';
            int newfd = open(file_name, O_CREAT|O_WRONLY|O_TRUNC, 0644);
            if(newfd < 0) 
            {
                perror("open failed!");
                return;
            }
            write(newfd, neirong, zijieshu);
            close(newfd);
        }
        else  history.add(recv_buf);
    }
    //服务器关闭连接
    else if (ret == 0)
    {
        close(fd);
        return;
    }
    else  history.add("receive failed!");
}

int main(void)
{
    int sockfd;
    struct sockaddr_in serv_addr;
    char send_buf[BUF_LEN] = {0};
    char recv_buf[BUF_LEN] = {0};

    //按钮回调
    send.callback(click_to_talk, &sockfd);
    send_file.callback(click_to_sendfile, &sockfd);

    sockfd = socket(AF_INET, SOCK_STREAM, 0);
 
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(SERVER_PORT);
    inet_pton(AF_INET, SERVER_IP, &serv_addr.sin_addr);
    connect(sockfd, (struct sockaddr *)&serv_addr, sizeof(serv_addr));
    if (sockfd < 0) 
    {
        perror("Connect Failed!");
        return 1;
    }
    printf("You are connected to server!\n");
 
    // 循环输入发送数据
    Fl::add_fd(sockfd, FL_READ, receive);
    win.end();
    win.show();
    int run = Fl::run();

    //关闭连接
    Fl::remove_fd(sockfd); 
    close(sockfd);

    return run;
}