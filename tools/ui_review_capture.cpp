/* UI review before/after capture. Compiled unchanged against the baseline and
 * the candidate trees (only APIs both have). Renders the real software UI at
 * the physical output sizes 640x480 (4:3) and 1280x720 (16:9) in EN/ES/PT-BR
 * and writes <scenario>-<lang>-<res>.png into the working directory. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "config.h"
#include "ui/ui.h"
#include "ui/draw.h"
#include "ui/host_hub.h"
#include "ui/hub_background.h"
#include "ui/library_view.h"
#include "ui/smart_keyboard.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

void ui_present(void) {}
static std::string ini;
char *storage_read(const char *,size_t *n){if(ini.empty())return NULL;char *p=(char*)malloc(ini.size()+1);memcpy(p,ini.c_str(),ini.size()+1);if(n)*n=ini.size();return p;}
bool storage_write(const char *,const void *data,size_t n){ini.assign((const char*)data,n);return true;}

static void save_png(const char *name)
{
    canvas_t *c=ui_canvas();unsigned char *rgb=(unsigned char*)malloc((size_t)c->w*c->h*3);
    for(int i=0;i<c->w*c->h;i++){rgb[i*3]=(unsigned char)(c->px[i]>>16);rgb[i*3+1]=(unsigned char)(c->px[i]>>8);rgb[i*3+2]=(unsigned char)c->px[i];}
    if(!stbi_write_png(name,c->w,c->h,3,rgb,c->w*3)){fprintf(stderr,"write failed %s\n",name);exit(2);}
    free(rgb);
}

static const char *const LANGS[3]={"en","es","ptbr"};
static const int LANG_ID[3]={CONFIG_LANGUAGE_ENGLISH,CONFIG_LANGUAGE_SPANISH,CONFIG_LANGUAGE_PT_BR};
static const struct ui_motion_policy STILL={false,true};

int main()
{
    static const char *const names[]={"Desktop","Steam Big Picture","The Elder Scrolls V: Skyrim Special Edition Anniversary Upgrade","Forza Horizon 5 Premium Edition","Hades","Celeste","Hollow Knight: Silksong Collector's Edition","Stardew Valley"};
    static uint32_t art[2][300*450];
    for(int k=0;k<2;k++)for(int y=0;y<450;y++)for(int x=0;x<300;x++){
        /* light covers on purpose: focus must stay visible over bright art */
        unsigned r=(unsigned)(200+k*30-y/20),g=(unsigned)(210-x/10),b=(unsigned)(190+k*20);
        art[k][y*300+x]=0xFF000000u|((r>255?255:r)<<16)|((g>255?255:g)<<8)|(b>255?255:b);}
    struct ui_app apps[8];memset(apps,0,sizeof(apps));
    for(int i=0;i<8;i++){apps[i].name=names[i];apps[i].art=(i%3==1)?NULL:art[i%2];apps[i].generation=(uint32_t)(i%2+1);}
    apps[1].running=true;
    ui_host host={"Gaming PC with a very long name","192.0.2.7",HOST_PAIRED,"Desktop","Sunshine"};
    ui_set_motion(false);
    hub_background_set_budget(0);
    for(int res=0;res<2;res++)for(int lang=0;lang<3;lang++){
        int w=res?1280:640,h=res?720:480;const char *rn=res?"1280x720":"640x480";
        char path[128];
        if(!ui_init_layout(w,h,res?UI_LAYOUT_16_9:UI_LAYOUT_4_3)){fprintf(stderr,"init failed\n");return 1;}
        /* The app hands the library covers already scaled to ui_art_size(). */
        {int aw,ah;ui_art_size(&aw,&ah);static uint32_t scaled[2][1280*1280];
         for(int k=0;k<2;k++)for(int y=0;y<ah;y++)for(int x=0;x<aw;x++)scaled[k][y*aw+x]=art[k][(y*450/ah)*300+(x*300/aw)];
         for(int i=0;i<8;i++)if(i%3!=1)apps[i].art=scaled[i%2];}
        ui_set_language(LANG_ID[lang]);ui_set_shell_status(1,"192.0.2.10",1000);
        /* 1. Empty library (filter/search with no result), Aurora grid */
        ui_set_theme(1);ui_set_library_layout(LIBRARY_GRID);
        ui_draw_library(&host,apps,0,0,"Favorites");
        snprintf(path,sizeof(path),"library-empty-aurora-%s-%s.png",LANGS[lang],rn);save_png(path);
        /* 2. Empty library, Classic theme + rail */
        ui_set_theme(0);ui_set_library_layout(LIBRARY_CLASSIC);
        ui_draw_library(&host,apps,0,0,"Favorites");
        snprintf(path,sizeof(path),"library-empty-classic-%s-%s.png",LANGS[lang],rn);save_png(path);
        /* 3. Library grid: long names, missing covers, focus on a light cover, running game */
        ui_set_theme(1);ui_set_library_layout(LIBRARY_GRID);
        ui_draw_library(&host,apps,8,2,"All Apps");
        snprintf(path,sizeof(path),"library-grid-aurora-%s-%s.png",LANGS[lang],rn);save_png(path);
        /* 4. Classic theme library rail (classic footer) */
        ui_set_theme(0);ui_set_library_layout(LIBRARY_CLASSIC);
        ui_draw_library(&host,apps,8,1,"All Apps");
        snprintf(path,sizeof(path),"library-rail-classic-%s-%s.png",LANGS[lang],rn);save_png(path);
        /* 5. Host Hub: offline PC selected */
        {ui_set_theme(1);struct ui_frame f;ui_hub_frame(&f,false);struct host_hub hub;hub_init(&hub);
         struct hub_card c[3];memset(c,0,sizeof(c));
         c[0].key=1;c[0].kind=HUB_CARD_HOST;c[0].status=DS_STATUS_OFFLINE;c[0].name="Gaming PC with a very long name";c[0].detail="192.0.2.7";
         c[1].key=2;c[1].kind=HUB_CARD_HOST;c[1].status=DS_STATUS_ONLINE;c[1].name="Office";
         c[2].key=HUB_PAIR_KEY;c[2].kind=HUB_CARD_PAIR;
         hub_sync(&hub,c,3,&f,0,&STILL);
         struct hub_view v;memset(&v,0,sizeof(v));v.cards=c;v.count=3;v.network_state=1;v.network_text="192.0.2.10";v.clock="21:45";
         hub_background_attach(&v);ui_draw_host_hub(&hub,&v,1,false,1000);
         snprintf(path,sizeof(path),"hub-offline-aurora-%s-%s.png",LANGS[lang],rn);save_png(path);}
        /* 6. Smart keyboard (7 footer hints), Aurora and Classic */
        for(int theme=0;theme<2;theme++){
            struct sk_state sk;sk_init(&sk,SK_MODE_TEXT,lang,"Search library","Type a game name","",64,NULL);
            ui_set_theme(theme);ui_draw_smart_keyboard(&sk);
            snprintf(path,sizeof(path),"keyboard-%s-%s-%s.png",theme?"aurora":"classic",LANGS[lang],rn);save_png(path);
        }
        /* 7. Context menu (in-dialog hints) */
        {ui_set_theme(0);ui_set_library_layout(LIBRARY_CLASSIC);ui_draw_library(&host,apps,8,1,"All Apps");
         struct ui_setting items[3]={{"Add to favorites","",""},{"Launch coverage","5 s",""},{"Remove shortcut","",""}};
         ui_draw_context_menu("Hollow Knight: Silksong",items,3,0,200,200);
         snprintf(path,sizeof(path),"context-menu-classic-%s-%s.png",LANGS[lang],rn);save_png(path);}
    }
    puts("capture done");
    return 0;
}
