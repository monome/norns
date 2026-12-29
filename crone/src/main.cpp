//
// Created by emb on 11/18/18.
//

#include <chrono>
#include <iostream>
#include <memory>
#include <thread>

#include "BufDiskWorker.h"
#include "MixerClient.h"
#include "OscInterface.h"
#include "SoftcutClient.h"

#include "crone.h"
#include "log.h"

static inline void sleep(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

static std::unique_ptr<crone::MixerClient> m;
static std::unique_ptr<crone::SoftcutClient> sc;

static void log_jack_error(const char *message) {
    norns_log(stderr, "%s\n", message);
}

static void log_jack_info(const char *message) {
    norns_log(stdout, "%s\n", message);
}

void crone_stop_input() {
    crone::OscInterface::deinit();
}

void crone_stop_audio() {
    m->getVuPoll()->shutdown();
    m->getTapePoll()->shutdown();
    sc->getPhasePoll()->shutdown();
    norns_log(stdout, "stopping clients\n");
    m->stop();
    sc->stop();
}

void crone_finish_disk() {
    crone::BufDiskWorker::stop();
    m->stopDisk();
    m->finishDisk();
    crone::BufDiskWorker::shutdown();
}

void crone_cleanup() {
    norns_log(stdout, "cleaning up clients...\n");
    m->cleanup();
    sc->cleanup();
    norns_log(stdout, "goodbye\n");
}

int crone_main() {
    using namespace crone;
    using std::cout;
    using std::endl;

    jack_set_error_function(log_jack_error);
    jack_set_info_function(log_jack_info);

    m = std::make_unique<MixerClient>();
    sc = std::make_unique<SoftcutClient>();
    crone_init(m.get(), sc.get());

    cout << "initializing buffer management worker.." << endl;
    BufDiskWorker::init(48000);

    cout << "setting up jack clients.." << endl;
    m->setup();
    sc->setup();

    cout << "starting jack clients.." << endl;
    m->start();
    sc->start();

    cout << "connecting ports... " << endl;
    m->connectAdcPorts();
    m->connectDacPorts();
    m->connect<2, 2>(sc.get(), MixerClient::SinkCut, SoftcutClient::SourceAdc);
    sc->connect<6, 6>(m.get(), 0, MixerClient::SourceCut);

    cout << "starting OSC interface..." << endl;
    OscInterface::init(m.get(), sc.get());
    OscInterface::printServerMethods();

    return 0;
}

#if 0
int main() {
    crone_main();

    cout << "entering main loop..." << endl;
    while(!OscInterface::shouldQuit())  {
        sleep(100);
    }
    
    crone_stop_input();
    crone_stop_audio();
    crone_finish_disk();
    crone_cleanup();

 }
#endif
