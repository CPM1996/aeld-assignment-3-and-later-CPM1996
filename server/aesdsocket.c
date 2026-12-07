#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <syslog.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <time.h>
#include "aesdsocket_linkedList.h"
#include "aesd_ioctl.h"

#define USE_AESD_CHAR_DEVICE

#ifdef USE_AESD_CHAR_DEVICE
#define SOCKETDATA_PATH "/dev/aesdchar"
#else
#define SOCKETDATA_PATH "/var/tmp/aesdsocketdata"
#endif
#define AESDSOCKET_PORT_STR "9000"

typedef struct
{
    LinkedListElement linkedListElem;
    pthread_t thread;
    int connSocketFd;
    struct in_addr clientAddr;
} CONN_INFO_T;

int globalServerRunning = 1;

// int sharedFd = -1;
pthread_mutex_t fdMutex;
LinkedList threadsList;


void signalHandler(int)
{
    syslog(LOG_INFO, "Caught signal, exiting");
    globalServerRunning = 0;
}

int joinCallback(LinkedListElement *elem, void *param)
{
    (void) param;

    return pthread_join(((CONN_INFO_T *)elem)->thread, NULL);
}

int attendConn(CONN_INFO_T *connInfo);
int processPacket(int connSocketFd, char *buf, int len);
int createConnTask(int connSocketFd, struct in_addr clientAddr);
#ifdef USE_AESD_CHAR_DEVICE
int processIoCtlCommand(int fileFd, char *buf, int len);
#else
void *timestampTask(void * param);
#endif

int main(const int argc, const char *argv[])
{
    struct sigaction sigAction = {0};
    int isDaemon = 0;

    int ret;
    
    
    int socketfd;
    struct addrinfo hints = {0};
    struct addrinfo *pAddrInfo = NULL;
    // struct sockaddr_in bindSAddrIn = {0};
    
    int connSocketFd;
    struct sockaddr_in connSockAddr;
    socklen_t conSockAddrLen = sizeof(connSockAddr);

#ifndef USE_AESD_CHAR_DEVICE
    pthread_t timestampThread;
#endif

    if(argc > 2)
    {
        printf("Error: only one argument is accepted\n");
        return -1;
    }

    if((argc == 2) && (!strcmp(argv[1], "-d")))
    {
        isDaemon = 1;
    }

    openlog("aesdsocket", 0, LOG_USER);

    sigAction.sa_handler = signalHandler;
    // sigAction.sa_flags = SA_RESTART;

    sigaction(SIGINT, &sigAction, NULL);
    sigaction(SIGTERM, &sigAction, NULL);

    socketfd = socket(AF_INET, SOCK_STREAM, 0);
    if(socketfd < 0)
    {
        syslog(LOG_ERR, "Error while creating socket: %m");
        return -1;
    }

    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    ret = getaddrinfo(NULL, AESDSOCKET_PORT_STR, &hints, &pAddrInfo);
    if(ret != 0)
    {
        syslog(LOG_ERR, "Error on getaddrinfo(): %s", gai_strerror(ret));
        close(socketfd);
        return -1;
    }

    ret = bind(socketfd, (struct sockaddr *) pAddrInfo->ai_addr, pAddrInfo->ai_addrlen);
    freeaddrinfo(pAddrInfo);
    if(ret != 0)
    {
        syslog(LOG_ERR, "Error while binding socket: %m");

        close(socketfd);
        return -1;
    }

    ret = listen(socketfd, 16);
    if(ret != 0)
    {
        syslog(LOG_ERR, "Error on listen(): %m");

        close(socketfd);
        return -1;
    }

    if(isDaemon)
    {
        ret = fork();
        if(ret <0)
        {
            syslog(LOG_ERR, "Error on fork(): %m");

            close(socketfd);
            return -1;
        }
        else if(ret > 0) // Parent process
        {
            return 0;
        }
    }

    // sharedFd = open(SOCKETDATA_PATH, O_RDWR | O_CREAT | O_APPEND, S_IRWXU);
    // if(sharedFd < 0)
    // {
    //     syslog(LOG_ERR, "Error on open(): %m");
    // 
    //     close(socketfd);
    //     return -1;
    // }

    pthread_mutex_init(&fdMutex, NULL);
    initLinkedList(&threadsList);

#ifndef USE_AESD_CHAR_DEVICE
    if(pthread_create(&timestampThread, NULL, timestampTask, NULL))
    {
        syslog(LOG_ERR, "Error on pthread_create(): %m");

        close(socketfd);
        return -1;
    }
#endif    

    while(globalServerRunning)
    {
        conSockAddrLen = sizeof(connSockAddr);

        connSocketFd = accept(socketfd, (struct sockaddr *) &connSockAddr, &conSockAddrLen);
        if(connSocketFd < 0)
        {
            if(errno != EINTR)
            {
                syslog(LOG_ERR, "Error on accept(): %m");
            }
            break;
        }

        createConnTask(connSocketFd, connSockAddr.sin_addr);
        // attendConn(connSocketFd);
    }

    travelList((LinkedList *) &threadsList, joinCallback, NULL);

#ifndef USE_AESD_CHAR_DEVICE
    pthread_join(timestampThread, NULL);
#endif

    pthread_mutex_destroy(&fdMutex);

    // if(sharedFd != -1)
    // {
    //     close(sharedFd);
    // }

#ifndef USE_AESD_CHAR_DEVICE
    remove(SOCKETDATA_PATH);
#endif
    close(socketfd);

    return 0;
}

int createConnTask(int connSocketFd, struct in_addr clientAddr)
{
    CONN_INFO_T *connInfo;

    connInfo = malloc(sizeof(CONN_INFO_T));
    if(connInfo == NULL)
    {
        return -1;
    }

    connInfo->connSocketFd = connSocketFd;
    connInfo->clientAddr = clientAddr;
    insertElement(&threadsList, (LinkedListElement *) connInfo);

    return pthread_create(&connInfo->thread, NULL, (void *(*)(void *)) attendConn, connInfo);
}

int attendConn(CONN_INFO_T *connInfo)
{
    int recvSize;
    int recvCompleted = 0;
    char dataBuffer[256];
    int connSocketFd = connInfo->connSocketFd;

    char *fullDataBuffer = NULL;
    int fullDataBufferSize = 0, fullDataBufferLen = 0;
    int i;
    char *src, *dst;

    syslog(LOG_INFO, "Accepted connection from %s", inet_ntoa(connInfo->clientAddr));

    while(!recvCompleted)
    {
        recvSize = recv(connSocketFd, dataBuffer, sizeof(dataBuffer), SA_RESTART);
        if((recvSize < 0) && (errno != EINTR))
        {
            syslog(LOG_ERR, "Error on recv(): %m");
            recvCompleted = 1;
        }
        else if(recvSize == 0)
        {
            recvCompleted = 1;
        }
        else
        {
            if(fullDataBufferLen + recvSize > fullDataBufferSize)
            {
                fullDataBufferSize += (recvSize > 1024) ? recvSize+1 : 1024;
                fullDataBuffer = realloc(fullDataBuffer, fullDataBufferSize);
                if(fullDataBuffer == NULL)
                {
                    syslog(LOG_ERR, "Error on realloc(): %m");
                    return -1;
                }
            }

            for(i = 0, src = dataBuffer, dst = &fullDataBuffer[fullDataBufferLen];
                i < recvSize;
                i++, fullDataBufferLen++, src++, dst++)
            {
                *dst = *src;
                if(*dst == '\n')
                {
                    processPacket(connSocketFd, fullDataBuffer, fullDataBufferLen+1);
                    
                    fullDataBufferLen = 0;
                    dst = fullDataBuffer;
                }
            }
        }
    }

    free(fullDataBuffer);
    close(connSocketFd);

    syslog(LOG_INFO, "Closed connection from %s", inet_ntoa(connInfo->clientAddr));

    // deleteElement((LinkedList *) threadsList, (LinkedListElement *) connInfo);

    return 0;
}

int processPacket(int connSocketFd, char *buf, int len)
{
    char readBuff[256];
    int readChars;
    int ret;
    int fileFd;

    pthread_mutex_lock(&fdMutex);

    fileFd = open(SOCKETDATA_PATH, O_RDWR | O_CREAT | O_APPEND, S_IRWXU);
    if(fileFd < 0)
    {
        syslog(LOG_ERR, "Error on open(): %m");
    
        pthread_mutex_unlock(&fdMutex);
        return -1;
    }

#ifdef USE_AESD_CHAR_DEVICE
    ret = processIoCtlCommand(fileFd, buf, len);
    if(ret < 0)
    {
        close(fileFd);
        pthread_mutex_unlock(&fdMutex);
        return -1;
    }

    if(ret)
#endif
    {
        lseek(fileFd, 0, SEEK_END);
        ret = write(fileFd, buf, len);
        if((ret < len) && (errno != EINTR))
        {
            close(fileFd);
            pthread_mutex_unlock(&fdMutex);
            return -1;
        }

        lseek(fileFd, 0, SEEK_SET);
    }
    
    errno = 0;
    do
    {
        readChars = read(fileFd, readBuff, sizeof(readBuff));
        if((readChars > 0))
        {
            send(connSocketFd, readBuff, readChars, 0);
        }

        if(errno == EINTR)
        {
            readChars = 1;
            errno = 0;
        }
    }while(readChars > 0);

    close(fileFd);
    pthread_mutex_unlock(&fdMutex);

    return 0;
}

#ifdef USE_AESD_CHAR_DEVICE
int processIoCtlCommand(int fileFd, char *buf, int len)
{
    int ret = 1;
    // unsigned int writeCmd, offsetCmd;
    unsigned int cmdLen;
    char *aux, *next;
    struct aesd_seekto seekTo;

    const static char command[] = "AESDCHAR_IOCSEEKTO:";

    cmdLen=strlen(command);

    do
    {
        if(len <= cmdLen)
        {
            break;
        }

        if(strncmp(buf, command, cmdLen) != 0)
        {
            break;
        }

        aux = buf + cmdLen;
        seekTo.write_cmd = (uint32_t)strtoul(aux, &next, 10);

        aux = next;
        if((aux == NULL) || (*aux != ','))
        {
            break;
        }

        aux++;
        seekTo.write_cmd_offset = (uint32_t)strtoul(aux, &next, 10);

        aux = next;
        if((aux == NULL) || (*aux != '\n'))
        {
            break;
        }

        if(ioctl(fileFd, AESDCHAR_IOCSEEKTO, &seekTo))
        {
            syslog(LOG_ERR, "Error on ioctl(): %m");
            ret = -1;
            break;
        }

        ret = 0;
    } while(0);

    return ret;
}
#else
void * timestampTask(void * param)
{
    (void) param;

    struct timespec currentTime;
    struct timespec lastTime;
    struct timespec waitTime;
    struct tm localTime;

    char buf[64];
    int len;
    int ret;
    int fileFd;

    waitTime.tv_sec = 0;
    waitTime.tv_nsec = 1000*10^6; //100ms
    clock_gettime(CLOCK_REALTIME, &lastTime);
    currentTime = lastTime;
    while(globalServerRunning)
    {
        localtime_r(&currentTime.tv_sec, &localTime);

        strftime(buf, sizeof(buf), "timestamp:%a, %d %b %Y %T %z", &localTime);
        len = strlen(buf);
        strncat(buf, "\n", sizeof(buf)-1-len);
        len++;

        pthread_mutex_lock(&fdMutex);

        fileFd = open(SOCKETDATA_PATH, O_RDWR | O_CREAT | O_APPEND, S_IRWXU);
        if(fileFd < 0)
        {
            syslog(LOG_ERR, "Error on open(): %m");
        
            pthread_mutex_unlock(&fdMutex);
            return NULL;
        }

        lseek(fileFd, 0, SEEK_END);
        ret = write(fileFd, buf, len);
        if((ret < len) && (errno != EINTR))
        {
            pthread_mutex_unlock(&fdMutex);
            return NULL;
        }

        close(fileFd);
        pthread_mutex_unlock(&fdMutex);

        lastTime = currentTime;
        while((globalServerRunning) && (abs(currentTime.tv_sec - lastTime.tv_sec) < 10))
        {
            nanosleep(&waitTime, NULL);
            clock_gettime(CLOCK_REALTIME, &currentTime);
        }
    }

    return NULL;
}
#endif