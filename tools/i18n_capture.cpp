/* Interface-language review captures and glyph audit on the real software
 * renderer. For every language (EN, ES, PT-BR, FR, IT, DE, PL, RU) at 640x480
 * (4:3) and 1280x720 (16:9) it writes:
 *   splash, network-failure message, Host Hub, Library grid, keyboard,
 *   confirmation dialog and a language settings page
 * as <scenario>-<lang>-<res>.png, plus glyphs-<res>.png with Ł/ł Œ/œ ß Ё/ё.
 * It fails (exit 3) when a code point used by any catalog has no glyph in
 * either Inter face, or when a drawn text command leaves the canvas.
 * Build/run: python -I tools/i18n_capture_build.py <out_dir> */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <set>
#include <string>
#include "config.h"
#include "ui/ui.h"
#include "ui/navigation.h"
#include "ui/draw.h"
#include "ui/font.h"
#include "ui/host_hub.h"
#include "ui/hub_background.h"
#include "ui/library_view.h"
#include "ui/smart_keyboard.h"
#include "ui/translations.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

void ui_present(void) {}
static std::string ini;
char *storage_read(const char *,size_t *n){if(ini.empty())return NULL;char *p=(char*)malloc(ini.size()+1);memcpy(p,ini.c_str(),ini.size()+1);if(n)*n=ini.size();return p;}
bool storage_write(const char *,const void *data,size_t n){ini.assign((const char*)data,n);return true;}

static int failures;
static void save_png(const char *name)
{
    canvas_t *c=ui_canvas();unsigned char *rgb=(unsigned char*)malloc((size_t)c->w*c->h*3);
    for(int i=0;i<c->w*c->h;i++){rgb[i*3]=(unsigned char)(c->px[i]>>16);rgb[i*3+1]=(unsigned char)(c->px[i]>>8);rgb[i*3+2]=(unsigned char)c->px[i];}
    if(!stbi_write_png(name,c->w,c->h,3,rgb,c->w*3)){fprintf(stderr,"write failed %s\n",name);exit(2);}
    free(rgb);
}
/* Every glyph quad stays on the canvas (CRT safe area is drawn inside it). */
static void check_bounds(const char *what)
{
    int n=0;const ui_draw_command *cmd=ui_draw_commands(&n);canvas_t *cv=ui_canvas();
    for(int i=0;i<n;i++)if(cmd[i].kind==UI_GLYPH &&
        (cmd[i].x<0 || cmd[i].y<0 || cmd[i].x+cmd[i].w>cv->w || cmd[i].y+cmd[i].h>cv->h)){
        fprintf(stderr,"out of bounds glyph in %s\n",what);failures++;return;}
}
static void shot(const char *scenario,const char *lang,const char *res)
{
    char path[160];snprintf(path,sizeof(path),"%s-%s-%s.png",scenario,lang,res);
    ui_draw_software();check_bounds(path);save_png(path);
}
static uint32_t next_cp(const unsigned char **s)
{
    const unsigned char *p=*s;uint32_t cp;int n;
    if(p[0]<0x80){cp=p[0];n=1;}else if((p[0]&0xE0)==0xC0){cp=p[0]&0x1F;n=2;}
    else if((p[0]&0xF0)==0xE0){cp=p[0]&0x0F;n=3;}else{cp=p[0]&0x07;n=4;}
    for(int i=1;i<n;i++)cp=(cp<<6)|(p[i]&0x3F);
    *s=p+n;return cp;
}

static const char *const TAGS[CONFIG_LANGUAGE_COUNT]={"en","es","ptbr","fr","it","de","pl","ru"};
static const struct ui_motion_policy STILL={false,true};

int main()
{
    if(!font_init()){fprintf(stderr,"fonts\n");return 1;}
    /* 1. Glyph audit: every code point of every catalog column, both faces. */
    std::set<uint32_t> cps;
    for(unsigned i=0;i<sizeof(ui_translations)/sizeof(ui_translations[0]);i++)
        for(int l=0;l<UI_CATALOG_COLUMNS;l++)if(ui_translations[i].tr[l]){
            const unsigned char *s=(const unsigned char*)ui_translations[i].tr[l];
            while(*s)cps.insert(next_cp(&s));}
    for(int l=0;l<CONFIG_LANGUAGE_COUNT;l++){const unsigned char *s=(const unsigned char*)ui_language_native_name(l);while(*s)cps.insert(next_cp(&s));}
    for(int r=0;r<3;r++)for(int c=0;c<12;c++)for(int sh=0;sh<2;sh++){
        const unsigned char *s=(const unsigned char*)sk_compact_key_label(SK_PAGE_CYRILLIC,sh?SK_SHIFT_ONCE:SK_SHIFT_OFF,r,c);while(*s)cps.insert(next_cp(&s));}
    int missing=0;
    for(uint32_t cp:cps)for(int face=0;face<2;face++)if(cp>=0x20 && !font_has_glyph(face,cp)){
        fprintf(stderr,"missing glyph U+%04X in face %d\n",(unsigned)cp,face);missing++;}
    printf("glyph audit: %zu code points, %d missing\n",cps.size(),missing);
    if(missing)failures++;

    static uint32_t art[2][300*450];
    for(int k=0;k<2;k++)for(int y=0;y<450;y++)for(int x=0;x<300;x++){
        unsigned r=(unsigned)(60+k*40+y/8),g=(unsigned)(70+x/6),b=(unsigned)(110+k*30);
        art[k][y*300+x]=0xFF000000u|((r>255?255:r)<<16)|((g>255?255:g)<<8)|(b>255?255:b);}
    static const char *const names[]={"Desktop","Steam Big Picture","\xd0\x92\xd0\xb5\xd0\xb4\xd1\x8c\xd0\xbc\xd0\xb0\xd0\xba \xd0\x9e\xd0\xbd\xd0\xbb\xd0\xb0\xd0\xb9\xd0\xbd","Forza Horizon 5 Premium Edition","Hades","Celeste","Hollow Knight: Silksong Collector's Edition","\xc5\x81\xc3\xb3" "d\xc5\xba Stra\xc3\x9f" "e"};
    struct ui_app apps[8];memset(apps,0,sizeof(apps));
    for(int i=0;i<8;i++){apps[i].name=names[i];apps[i].generation=(uint32_t)(i%2+1);}
    apps[1].running=true;
    ui_host host={"Gaming PC","192.0.2.7",HOST_PAIRED,"Desktop","Sunshine"};
    ui_set_motion(false);hub_background_set_budget(0);
    for(int res=0;res<2;res++){
        int w=res?1280:640,h=res?720:480;const char *rn=res?"1280x720":"640x480";
        /* 2. Glyph sheet: Polish, French, German and Russian letters at menu sizes. */
        if(!ui_init_layout(w,h,res?UI_LAYOUT_16_9:UI_LAYOUT_4_3))return 1;
        ui_set_language(CONFIG_LANGUAGE_ENGLISH);
        {struct ui_setting rows[4]={
            {"\xc5\x81\xc3\xb3" "d\xc5\xba \xc5\x82\xc3\xb3" "d\xc5\xba \xc4\x85\xc4\x87\xc4\x99\xc5\x84\xc3\xb3\xc5\x9b\xc5\xba\xc5\xbc \xc4\x84\xc4\x86\xc4\x98\xc5\x83\xc3\x93\xc5\x9a\xc5\xb9\xc5\xbb","\xc5\x92uvre \xc5\x93uf \xc3\xa7\xc3\xa9\xc3\xa8\xc3\xaa\xc3\xab\xc3\xae\xc3\xaf\xc3\xb4\xc3\xb9\xc3\xbb\xc3\xbc\xc3\xbf","\xc3\x9f Stra\xc3\x9f" "e \xc3\xa4\xc3\xb6\xc3\xbc \xc3\x84\xc3\x96\xc3\x9c \xe2\x80\x9e\xe2\x80\x9c \xc2\xab\xc2\xbb \xe2\x80\x93 \xe2\x84\x96"},
            {"\xd0\x81\xd0\xb6 \xd1\x91\xd0\xb6\xd0\xb8\xd0\xba \xd0\xaa\xd1\x8a \xd0\xac\xd1\x8c","\xd0\x99\xd0\xa6\xd0\xa3\xd0\x9a\xd0\x95\xd0\x9d \xd0\x93\xd0\xa8\xd0\xa9\xd0\x97\xd0\xa5\xd0\xaa","\xd0\xb9\xd1\x86\xd1\x83\xd0\xba\xd0\xb5\xd0\xbd \xd0\xb3\xd1\x88\xd1\x89\xd0\xb7\xd1\x85\xd1\x8a \xd1\x84\xd1\x8b\xd0\xb2\xd0\xb0\xd0\xbf\xd1\x80\xd0\xbe\xd0\xbb\xd0\xb4\xd0\xb6\xd1\x8d \xd1\x8f\xd1\x87\xd1\x81\xd0\xbc\xd0\xb8\xd1\x82\xd1\x8c\xd0\xb1\xd1\x8e"},
            {"\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82, Xbox 360! \xd0\x81\xd0\xb6","Espa\xc3\xb1ol \xc2\xbf\xc2\xa1 Portugu\xc3\xaas \xc3\xa3\xc3\xb5\xc3\xa7","Fran\xc3\xa7" "ais Italiano Deutsch Polski \xd0\xa0\xd1\x83\xd1\x81\xd1\x81\xd0\xba\xd0\xb8\xd0\xb9"},
            {"\xc3\x80\xc3\x88\xc3\x89\xc3\x8c\xc3\x92\xc3\x99 \xc3\xa0\xc3\xa8\xc3\xa9\xc3\xac\xc3\xb2\xc3\xb9","\xd0\x81\xd0\x81 \xd1\x91\xd1\x91","Mbit/s Mb/s \xd0\x9c\xd0\xb1\xd0\xb8\xd1\x82/\xd1\x81 \xd0\x9a\xd0\x98\xd0\xb1"}};
         ui_set_page(UI_SETTINGS);ui_draw_settings_page("Glyphs",rows,4,1);
         char path[64];snprintf(path,sizeof(path),"glyphs-%s.png",rn);ui_draw_software();save_png(path);}
        for(int lang=0;lang<CONFIG_LANGUAGE_COUNT;lang++){
            if(!ui_init_layout(w,h,res?UI_LAYOUT_16_9:UI_LAYOUT_4_3))return 1;
            {int aw,ah;ui_art_size(&aw,&ah);static uint32_t scaled[2][1280*1280];
             for(int k=0;k<2;k++)for(int y=0;y<ah;y++)for(int x=0;x<aw;x++)scaled[k][y*aw+x]=art[k][(y*450/ah)*300+(x*300/aw)];
             for(int i=0;i<8;i++)apps[i].art=(i%3==1)?NULL:scaled[i%2];}
            ui_set_language(lang);ui_set_shell_status(1,"192.0.2.10",1000);ui_set_theme(1);
            const char *L=TAGS[lang];
            /* 3. Opening splash with its status line. */
            ui_splash_restart();ui_draw_splash("Connecting to the network...",4000);shot("splash",L,rn);
            /* 4. Network failure (offline start). */
            ui_draw_message(ICON_ERROR,"Network unavailable","Network unavailable. Saved computers stay listed.");shot("network-error",L,rn);
            /* 5. Host Hub. */
            {struct ui_frame f;ui_hub_frame(&f,false);struct host_hub hub;hub_init(&hub);
             struct hub_card c[3];memset(c,0,sizeof(c));
             c[0].key=1;c[0].kind=HUB_CARD_HOST;c[0].status=DS_STATUS_ONLINE;c[0].name="Gaming PC";c[0].detail="192.0.2.7";
             c[1].key=2;c[1].kind=HUB_CARD_HOST;c[1].status=DS_STATUS_OFFLINE;c[1].name="Office";
             c[2].key=HUB_PAIR_KEY;c[2].kind=HUB_CARD_PAIR;
             hub_sync(&hub,c,3,&f,0,&STILL);
             struct hub_view v;memset(&v,0,sizeof(v));v.cards=c;v.count=3;v.network_state=1;v.network_text="192.0.2.10";v.clock="21:45";
             hub_background_attach(&v);ui_draw_host_hub(&hub,&v,1,false,1000);shot("hub",L,rn);}
            /* 6. Library grid (game names are never translated). */
            ui_set_library_layout(LIBRARY_GRID);ui_draw_library(&host,apps,8,2,"All Apps");shot("library",L,rn);
            /* 7. Keyboard: Russian starts on ЙЦУКЕН; others on Latin, suggestions per dictionary. */
            {struct sk_state sk;sk_init(&sk,SK_MODE_SEARCH,SK_LANG_EN,"Search library","Enter a game or app name. B cancels.",
                 lang==CONFIG_LANGUAGE_RUSSIAN?"\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82":"",64,NULL);
             sk_configure_language(&sk,lang);sk.row=2;sk.col=lang==CONFIG_LANGUAGE_RUSSIAN?9:4;
             ui_set_theme(0);ui_draw_smart_keyboard(&sk);shot("keyboard",L,rn);ui_set_theme(1);}
            /* 8. Confirmation dialog (body text is translated too). */
            ui_set_library_layout(LIBRARY_GRID);ui_draw_library(&host,apps,8,2,"All Apps");
            ui_draw_confirm("Restore app display?","This changes only the app render target, interface layout and UI margin. App restart required. Physical component output must be 480i, TV 16:9 mode Off.","Use CRT layout");
            shot("confirm",L,rn);
            /* 9. Interface settings rows with the language choice and the
             *    resolution rows whose labels were corrected. */
            {ui_set_page(UI_SETTINGS);
             struct ui_setting rows[4]={
                {"Interface language",lang?ui_language_native_name(lang):ui_translate("Auto (Xbox language)"),
                 "Language of the MoonX360 menus. Auto follows the language set on the Xbox; languages without a catalog use English. Applies immediately. Game, PC and profile names and diagnostic logs are not translated."},
                {"Interface resolution","720p","Resolution MoonX360 draws at, for menus and the stream picture: Auto, widescreen 480p, 720p, 1080p or 640x480 (4:3). The Xbox scales it to its video output. Applies after restarting the app; it does not change the cable or TV mode."},
                {"Detected video output","1280x720p 59.94 Hz","Video output the Xbox reports (read-only). HDMI, VGA or component mode is set in the Xbox dashboard."},
                {"Stream resolution","1280x720","Resolution requested from the PC for the next stream. A: enter a custom size. Left/Right: common sizes. Interface resolution and the Xbox video output are separate settings."}};
             int kinds[4]={UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_INFO,UI_OPTION_CYCLE};
             for(int sel=0;sel<4;sel+=3){ui_draw_settings_options("Interface",rows,kinds,4,sel);
                 char sc[32];snprintf(sc,sizeof(sc),"settings-%d",sel);shot(sc,L,rn);}}
        }
    }
    printf("i18n capture done, failures=%d\n",failures);
    return failures?3:0;
}
