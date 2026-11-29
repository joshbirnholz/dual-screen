#include "../../src/net/gamepad_mic_pipe.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <vector>
int main() {
#if defined(__linux__) || defined(__APPLE__)
    char directory[]="/tmp/dualscreen-gamepad-mic-test-XXXXXX";
    assert(mkdtemp(directory));
    const std::string fifo=std::string(directory)+"/capture";
    assert(mkfifo(fifo.c_str(),0600)==0);
    int reader=::open(fifo.c_str(),O_RDONLY|O_NONBLOCK);
    assert(reader>=0); setenv("DUALSCREEN_GAMEPAD_MIC_FIFO",fifo.c_str(),1);
    {
        ds::net::GamePadMicPipe pipe; assert(pipe.open());
        int16_t expected[160]; for(int i=0;i<160;++i) expected[i]=static_cast<int16_t>(i*21-1200);
        pipe.write(expected,160); int16_t got[160]; assert(read(reader,got,sizeof got)==sizeof got);
        assert(!std::memcmp(expected,got,sizeof got));
        // A consumer that stops reading cannot stall the stream worker.
        alarm(3); for(int i=0;i<10000;++i) pipe.write(expected,160); alarm(0);
        close(reader); pipe.write(expected,160); // disconnected source: no SIGPIPE crash
    }
    const std::string regular=std::string(directory)+"/regular";
    FILE *f=fopen(regular.c_str(),"wb"); assert(f); fputs("keep",f); fclose(f);
    setenv("DUALSCREEN_GAMEPAD_MIC_FIFO",regular.c_str(),1);
    { ds::net::GamePadMicPipe pipe; assert(!pipe.open()); }
    const std::string link=std::string(directory)+"/link"; assert(symlink(fifo.c_str(),link.c_str())==0);
    setenv("DUALSCREEN_GAMEPAD_MIC_FIFO",link.c_str(),1);
    { ds::net::GamePadMicPipe pipe; assert(!pipe.open()); }
    unlink(link.c_str()); unlink(regular.c_str()); unlink(fifo.c_str()); rmdir(directory);
#endif
    puts("GamePad microphone FIFO: PCM, backpressure, disconnect and file validation passed");
}
