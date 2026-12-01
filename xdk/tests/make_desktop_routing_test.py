"""Exercise the real XDK input loop with deterministic simulated XInput samples."""
from pathlib import Path
import sys
root=Path(__file__).resolve().parents[2]
fixture=(root/'xdk/tests/controller_hotplug_fixture.cpp').read_text()
source=(root/'xdk/src/input_xdk.cpp').read_text()
source=source[source.index('static volatile LONG desktop_snapshot'):]
fixture=fixture[:fixture.index('int main(){')]
fixture=fixture.replace('static DWORD tick;', 'static bool legacy_scenario,port_scenario,pc_guide_scenario,pc_guide_toggle_desktop;static DWORD tick;')
a=fixture.index('static void Sleep(DWORD ms)');b=fixture.index('{',a)+1;depth=1
while depth:
    depth+=(fixture[b]=='{')-(fixture[b]=='}');b+=1
fixture=fixture[:a]+r'''
static void Sleep(DWORD ms){assert(ms==4);tick+=ms;sleep_count++;
    samples[0].Gamepad.wButtons=0;samples[0].Gamepad.sThumbLX=0;
    if(pc_guide_scenario){
        for(int i=0;i<MAX_PADS;i++)samples[i].Gamepad.wButtons=0;
        if(pc_guide_toggle_desktop && sleep_count==1)samples[0].Gamepad.wButtons=BACK_FLAG|RS_CLK_FLAG;
        if(sleep_count>=4 && sleep_count<=70)samples[0].Gamepad.wButtons=XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if(sleep_count==71)samples[0].Gamepad.wButtons=XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if(sleep_count>=76 && sleep_count<=82)samples[0].Gamepad.wButtons=XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if(sleep_count>=110 && sleep_count<=120)samples[0].Gamepad.wButtons=XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if(sleep_count==114)guide=true;
        if(sleep_count==121)guide=false;
        if(sleep_count>=125)stream_active=0;
        return;
    }
    if(port_scenario){
        for(int i=0;i<MAX_PADS;i++)samples[i].Gamepad.wButtons=0;
        if(sleep_count==3 || sleep_count==4)samples[2].Gamepad.wButtons=A_FLAG;
        if(sleep_count==5){connected[2]=false;connected[3]=true;}
        if(sleep_count==6)assert(mouse_up==1);
        if(sleep_count>=32 && sleep_count<=34)samples[3].Gamepad.wButtons=A_FLAG;
        if(sleep_count==35)guide=true;
        if(sleep_count==37)guide=false;
        if(sleep_count>=42)stream_active=0;
        return;
    }
    if(legacy_scenario){
        if(sleep_count==3 || sleep_count==4 || sleep_count==17 || sleep_count==18 || sleep_count==25)samples[0].Gamepad.wButtons=A_FLAG;
        if(sleep_count==5 || sleep_count==6 || sleep_count==9)samples[0].Gamepad.wButtons=BACK_FLAG;
        if(sleep_count==7 || sleep_count==8)samples[0].Gamepad.wButtons=BACK_FLAG|RS_CLK_FLAG;
        if(sleep_count==8)assert(!(desktop_snapshot&(1<<11)) && !mouse_mode);
        if(sleep_count==11)samples[0].Gamepad.wButtons=BACK_FLAG|LS_CLK_FLAG;
        if(sleep_count==12)assert(quick_snapshot&QUICK_OPEN);
        if(sleep_count==13)samples[0].Gamepad.wButtons=B_FLAG;
        if(sleep_count==15 || sleep_count==23)samples[0].Gamepad.wButtons=BACK_FLAG|RS_CLK_FLAG;
        if(sleep_count==17)assert(mouse_mode && (desktop_snapshot&(1<<11)));
        if(sleep_count==19)guide=true;
        if(sleep_count==21)guide=false;
        if(sleep_count>=27)stream_active=0;
        return;
    }
    if(sleep_count==3 || sleep_count==4)samples[0].Gamepad.wButtons=A_FLAG;
    if(sleep_count==5 || sleep_count==6){samples[0].Gamepad.wButtons=A_FLAG;samples[0].Gamepad.sThumbLX=25000;}
    if(sleep_count==7)samples[0].Gamepad.wButtons=Y_FLAG|A_FLAG;
    if(sleep_count==11)samples[0].Gamepad.wButtons=A_FLAG;
    if(sleep_count==15)samples[0].Gamepad.wButtons=B_FLAG;
    if(sleep_count==19)samples[0].Gamepad.wButtons=BACK_FLAG|LB_FLAG|RB_FLAG|X_FLAG;
    if(sleep_count==23)samples[0].Gamepad.wButtons=BACK_FLAG|LS_CLK_FLAG;
    if(sleep_count>=27 && sleep_count<=35 && (sleep_count-27)%4==0)samples[0].Gamepad.wButtons=DOWN_FLAG;
    if(sleep_count==39)samples[0].Gamepad.wButtons=X_FLAG;
    if(sleep_count==43 || sleep_count==47)samples[0].Gamepad.wButtons=A_FLAG;
    // Assert the input owner's published snapshots, not a separate policy model.
    if(sleep_count==8)assert((desktop_snapshot&3)==DESK_KEYBOARD);
    if(sleep_count==20)assert(quick_snapshot&QUICK_STATS);
    if(sleep_count==24)assert(quick_snapshot&QUICK_OPEN);
    if(sleep_count==40)assert(((quick_snapshot>>QUICK_PAGE_SHIFT)&3)==QUICK_DESKTOP_PAGE);
    if(sleep_count==46)assert(!(desktop_snapshot&(1<<11)));
    if(sleep_count>=50)stream_active=0;
}
''' +fixture[b:]
fixture=fixture.replace('/* ACTUAL_INPUT */',source)
fixture=fixture.replace('static DWORD XInputGetKeyboardState(DWORD user,XINPUT_KEYBOARDSTATE *out){',
                        'static DWORD XInputGetKeyboardState(DWORD user,XINPUT_KEYBOARDSTATE *out){if(pc_guide_scenario)return ERROR_DEVICE_NOT_CONNECTED;')
fixture=fixture.replace('static std::vector<event> events;', 'static std::vector<event> events;static unsigned moves,mouse_down,mouse_up,utf8;')
fixture=fixture.replace('events.push_back(e);return 0;', r'if(!pc_guide_scenario && (port_scenario || (!legacy_scenario && tick<184)) && (buttons || lt || lx)){printf("LEAK tick=%u poll=%d port_scenario=%d port=%d buttons=%x lt=%u lx=%d\n",tick,sleep_count,port_scenario,port,buttons,lt,lx);fflush(stdout);assert(false);}events.push_back(e);return 0;',1)
fixture=fixture.replace('int LiSendMouseMoveEvent(short,short){return 0;}', 'int LiSendMouseMoveEvent(short,short){moves++;return 0;}')
fixture=fixture.replace('int LiSendMouseButtonEvent(char,int){return 0;}', 'int LiSendMouseButtonEvent(char action,int){if(action==BUTTON_ACTION_PRESS)mouse_down++;else mouse_up++;return 0;}')
fixture=fixture.replace('int LiSendUtf8TextEvent(const char*,unsigned){return 0;}', 'int LiSendUtf8TextEvent(const char *s,unsigned n){assert(n==1 && *s==\'g\');utf8++;return 0;}')
fixture+=r'''
int main(){
    connected[0]=true;desktop_defaults(&desktop_settings);desktop_initial=true;
    input_stream_start();input_stream_main(NULL);input_stream_stop();
    assert(moves && mouse_down==1 && mouse_up==1 && utf8==1);
    bool game=false;for(size_t i=0;i<events.size();i++)if(events[i].buttons==A_FLAG)game=true;
    assert(game && !desktop_snapshot && keyboard_down==keyboard_up);
    legacy_scenario=true;tick=sleep_count=0;events.clear();mouse_down=mouse_up=0;guide=false;
    memset(samples,0,sizeof(samples));input_stream_start();input_stream_main(NULL);input_stream_stop();
    assert(mouse_down==2 && mouse_up==2); // Both drags use the unified mode; Guide releases the second
    game=false;for(size_t i=0;i<events.size();i++)if(events[i].buttons==A_FLAG)game=true;
    assert(game);
    port_scenario=true;legacy_scenario=false;tick=sleep_count=0;events.clear();mouse_down=mouse_up=0;guide=false;
    memset(connected,0,sizeof(connected));memset(samples,0,sizeof(samples));memset(next_probe_ms,0,sizeof(next_probe_ms));
    connected[2]=true;input_stream_start();input_stream_main(NULL);input_stream_stop();
    assert(mouse_down==2 && mouse_up==2 && !desktop_snapshot);
    pc_guide_scenario=true;port_scenario=false;legacy_scenario=false;
    for(int desktop_case=0;desktop_case<3;desktop_case++) {
        tick=sleep_count=0;events.clear();guide=false;
        memset(connected,0,sizeof(connected));memset(samples,0,sizeof(samples));memset(next_probe_ms,0,sizeof(next_probe_ms));
        connected[0]=true;desktop_initial=desktop_case==1;pc_guide_toggle_desktop=desktop_case==2;
        input_configure_guide(true,0u);
        unsigned keys_before=keyboard_down,mouse_before=mouse_down;
        input_stream_start();input_stream_main(NULL);input_stream_stop();
        int special_presses=0,special_releases=0,leaked_combo=0;bool was_special=false;
        for(size_t i=0;i<events.size();i++){
            if(events[i].buttons&(PLAY_FLAG|RB_FLAG))leaked_combo++;
            bool now_sp=(events[i].buttons&SPECIAL_FLAG)!=0;
            if(now_sp && !was_special)special_presses++;
            if(!now_sp && was_special)special_releases++;
            was_special=now_sp;
        }
        assert(!leaked_combo && special_presses==2 && special_releases==2 && !was_special);
        assert(keyboard_down==keys_before && mouse_down==mouse_before);
    }
    puts("PASS: real XDK input loop Desktop drag/keyboard/UTF8/overlay/Quick Menu, zero gamepad leakage, Desktop-to-game transition and modifier cleanup (simulated devices).");
}
'''
Path(sys.argv[1]).write_text(fixture)
