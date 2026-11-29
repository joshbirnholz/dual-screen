#pragma once
#include <cstdint>
#include <cstdlib>
#include <string>
#if defined(__linux__) || defined(__APPLE__)
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace ds::net {
// Optional user-created FIFO for a Linux virtual capture device. All writes
// are nonblocking; a missing or slow audio server cannot delay the game.
class GamePadMicPipe {
public:
    ~GamePadMicPipe() {
#if defined(__linux__) || defined(__APPLE__)
        if(fd_>=0) close(fd_);
#endif
    }
    bool open() {
#if defined(__linux__) || defined(__APPLE__)
        const char* path=std::getenv("DUALSCREEN_GAMEPAD_MIC_FIFO");
        if(!path || !*path) return false;
        struct stat before{};
        if(lstat(path,&before)!=0 || !S_ISFIFO(before.st_mode) || before.st_uid!=getuid()) return false;
        fd_=::open(path,O_WRONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
        struct stat after{};
        if(fd_<0) return false;
        if(fstat(fd_,&after)!=0 || !S_ISFIFO(after.st_mode) || after.st_uid!=getuid()) { close(fd_); fd_=-1; return false; }
        // This object's only writer is the media worker, which exits after
        // closing it. Block SIGPIPE on that thread if the source disappears.
        sigset_t blocked; sigemptyset(&blocked); sigaddset(&blocked,SIGPIPE);
        pthread_sigmask(SIG_BLOCK,&blocked,nullptr);
        return true;
#else
        return false;
#endif
    }
    void write(const int16_t* samples,int count) {
#if defined(__linux__) || defined(__APPLE__)
        if(fd_>=0 && count>0) { const auto ignored=::write(fd_,samples,static_cast<std::size_t>(count)*2); (void)ignored; }
#else
        (void)samples; (void)count;
#endif
    }
private:
    int fd_=-1;
};
}
