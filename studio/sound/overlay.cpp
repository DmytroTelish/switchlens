// SPDX-License-Identifier: GPL-2.0-or-later
// Manual controller for Studio Sound. The USB stream belongs to the worker.
#define TESLA_INIT_IMPL
#include <tesla.hpp>
#include "panel.h"
#include "settings.h"

namespace {
bool mounted;
constexpr tsl::Color white(15,15,15,15), dim(10,11,12,15), mint(3,14,12,15), amber(15,11,4,15);

class SoundGui final : public tsl::Gui {
    SoundSettings settings{DefaultVolume,false,0};
    PanelResult status{PanelWaiting,0};
    tsl::elm::StepTrackBar *slider=nullptr;
    tsl::elm::ToggleListItem *mute=nullptr;
    uint64_t nextPoll=0;
    bool badSettings=false;
    tsl::elm::ListItem *boost=nullptr;
    const char *boostLabel() const {
        constexpr const char *labels[]={"Off","+6 dB","+12 dB","+18 dB"};
        return labels[settings.boost];
    }

    static uint64_t now() { return armTicksToNs(armGetSystemTick())/1000000; }
    void command(PanelAction action) {
        if (!mounted) return;
        tsl::hlp::doWithSmSession([&]{ status=soundPanel(action); });
        nextPoll=now()+(action==PanelPoll ? 500 : 1000);
    }
    void save(SoundSettings desired) {
        badSettings=!mounted || !writeSettings(SOUND_SETTINGS,desired);
        if (!badSettings) settings=desired;
        else if (mounted) readSettings(SOUND_SETTINGS,&settings);
        slider->setProgress(settings.volume/5);
        mute->setState(settings.muted);
        boost->setValue(boostLabel());
    }
    const char *headline() const {
        if (!mounted) return "SD unavailable";
        if (badSettings) return "Check audio settings";
        switch (status.state) {
            case PanelWaiting: return "Checking display";
            case PanelReady: return "Ready for audio";
            case PanelStarting: return "Starting audio";
            case PanelRunning: return "Worker running";
            case PanelStopping: return "Stopping audio";
            case PanelReset: return "Request cleared";
            case PanelBlocked: return "Select Stop to reset";
            default: return "Control unavailable";
        }
    }

public:
    tsl::elm::Element *createUI() override {
        if (mounted) badSettings=!readSettings(SOUND_SETTINGS,&settings);
        command(PanelPoll);
        auto *frame=new tsl::elm::OverlayFrame("Studio Sound","0.2.1    /    Apple Studio Display");
        auto *list=new tsl::elm::List();
        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer *r,s32 x,s32 y,s32 w,s32) {
            const bool error=badSettings || !mounted || status.state==PanelError;
            r->drawRect(x,y+6,w,104,tsl::Color(2,3,4,15));
            r->drawCircle(x+22,y+31,6,true,error ? amber : mint);
            r->drawString(headline(),false,x+42,y+39,22,white);
            char text[64];
            if (badSettings) snprintf(text,sizeof text,"Could not read or save volume");
            else if (status.state==PanelError) snprintf(text,sizeof text,"Result %08X   /   Try the NRO",status.rc);
            else snprintf(text,sizeof text,"Volume    %u%%     %s",settings.volume,
                          settings.muted ? "Muted" : settings.volume ? "" : "Silent");
            r->drawString(text,false,x+20,y+85,21,error ? amber : mint);
        }),118);
        slider=new tsl::elm::StepTrackBar("♪",21);
        slider->setProgress(settings.volume/5);
        slider->setValueChangedListener([this](u8 n) {
            if (n<=20 && n*5u!=settings.volume) save({n*5u,settings.muted,settings.boost});
        });
        list->addItem(slider);
        mute=new tsl::elm::ToggleListItem("Mute",settings.muted);
        mute->setStateChangedListener([this](bool on){save({settings.volume,on,settings.boost});});
        list->addItem(mute);
        boost=new tsl::elm::ListItem("Game boost",boostLabel());
        boost->setClickListener([this](u64 keys) {
            if (!(keys&HidNpadButton_A)) return false;
            save({settings.volume,settings.muted,(settings.boost+1)%4});
            return true;
        });
        list->addItem(boost);
        auto *start=new tsl::elm::ListItem("Start game audio");
        start->setClickListener([this](u64 keys) {
            if (!(keys&HidNpadButton_A)) return false;
            command(PanelStart);
            return true;
        });
        list->addItem(start);
        auto *stop=new tsl::elm::ListItem("Stop / reset");
        stop->setClickListener([this](u64 keys) {
            if (!(keys&HidNpadButton_A)) return false;
            command(PanelStop);
            return true;
        });
        list->addItem(stop);
        list->addItem(new tsl::elm::CustomDrawer([](tsl::gfx::Renderer *r,s32 x,s32 y,s32,s32) {
            r->drawString("Left / right adjusts volume by 5%.",false,x+10,y+27,17,dim);
            r->drawString("A cycles boost. Start low.",false,x+10,y+51,17,dim);
            r->drawString("Stop before sleep or unplugging.",false,x+10,y+75,17,dim);
        }),82);
        frame->setContent(list);
        return frame;
    }
    void update() override {
        if (mounted && now()>=nextPoll) command(PanelPoll);
    }
};

class SoundOverlay final : public tsl::Overlay {
public:
    void initServices() override { mounted=fsdevMountSdmc()==0; }
    void exitServices() override { if (mounted) fsdevUnmountDevice("sdmc"); }
    std::unique_ptr<tsl::Gui> loadInitialGui() override { return initially<SoundGui>(); }
};
}

int main(int argc,char **argv) { return tsl::loop<SoundOverlay>(argc,argv); }
