#include "theme_icon.h"

static void testTheme(App& app) {
    const auto before=app.prefs;
    CHECK(app.mode==Mode::Home && !app.palette.active());
    const auto contrast=[](ui::Color a,ui::Color b) {
        auto luminance=[](ui::Color rgb) {
            auto channel=[](unsigned v) {
                double s=(v&255)/255.;
                return s<=.04045?s/12.92:std::pow((s+.055)/1.055,2.4);
            };
            return .2126*channel(rgb>>16)+.7152*channel(rgb>>8)+.0722*channel(rgb);
        };
        const double x=luminance(a)+.05,y=luminance(b)+.05;
        return std::max(x,y)/std::min(x,y);
    };
    auto checkTheme=[&](ui::Color color) {
        const auto t=ui::themeFor(color);
        CHECK(t.accent==color && contrast(t.accent,t.onAccent)>=4.5);
        CHECK(contrast(t.ink,t.soft)>=4.5 && contrast(t.text,t.surface)>=4.5);
        auto icon=makeThemeIcon(color,32);
        CHECK(icon && DestroyIcon(icon));
    };
    for(auto color:ui::themePresets)checkTheme(color);
    for(auto color:{0xff000000u,0xffffffffu,0xffffff00u,0xff757575u,0xff767676u,0xff777777u})
        checkTheme(color);

    auto save=[&](const Frame& f,const wchar_t* label) {
        std::wstring path,error;
        CHECK(savePng(f,app.files.captures,label,path,error));
    };
    auto home=[&]{return renderTest(app,homeW*3/2,homeH*3/2,1.5f);};
    auto tap=[&](int id) {
        auto it=std::find_if(app.hits.begin(),app.hits.end(),[&](const auto& h){return h.id==id;});
        CHECK(it!=app.hits.end());
        const auto b=it->box;
        const ui::Pt at{b.X+b.Width/2,b.Y+b.Height/2};
        CHECK(app.hit(at)==id);
        app.down(at);app.up(at);
    };
    auto input=[&](int index,const wchar_t* value) {
        auto edit=app.palette.edit[index];
        CHECK(SetWindowTextW(edit,value));
        app.paletteChanged(edit);
    };
    // Sample the unobstructed top of the screenshot button, also visible
    // under the dim layer when previewing the custom theme.
    auto swatch=[](const Frame& f){return f.pixels[165*f.width+192];};
    constexpr ui::Color ink=0xffe85139u,mint=0xff39c5bbu,violet=0xff6857d9u;
    app.prefs.customColor=ink;app.prefs.color=6;app.prefs.thickness=1;
    app.hover=0;
    home();
    for(int i=5;i>=0;--i) {
        CHECK(app.hit({171.f+i*32,584})==ui::Theme0+i);
        tap(ui::Theme0+i);
        CHECK(app.files.read().themeColor==ui::themePresets[i]);
        CHECK(swatch(home())==ui::themePresets[i]);
    }
    tap(ui::Theme0+1);
    CHECK(app.prefs.themeColor==mint);
    save(home(),L"ThemeMint");
    tap(ui::ThemePick);
    auto& p=app.palette;
    CHECK(p.active() && p.forTheme && p.original==mint && p.color==mint);
    const auto original=swatch(home());
    input(0,L"#6857d9");
    const auto preview=home();
    CHECK(p.color==violet && swatch(preview)!=original);
    CHECK(app.prefs.themeColor==mint && app.files.read().themeColor==mint);
    save(preview,L"ThemePicker");
    app.key(VK_ESCAPE);
    CHECK(!p.active() && swatch(home())==mint && app.files.read().themeColor==mint);
    tap(ui::ThemePick);
    home();
    input(1,L"256");tap(ColorPicker::Accept);
    CHECK(p.active() && p.invalid==1 && app.prefs.themeColor==mint);
    input(1,L"104");input(2,L"87");input(3,L"217");
    tap(ColorPicker::Accept);
    CHECK(!p.active() && swatch(home())==violet && app.prefs.themeColor==violet);
    const auto stored=app.files.read();
    CHECK(stored.themeColor==violet && stored.color==6 && stored.customColor==ink);

    const auto image=testCard();
    app.mode=Mode::Preview;
    app.edit(image,true);
    auto render=[&]{return renderTest(app,1120,744,1);};
    render();
    CHECK(app.flatten().pixels==image->pixels);
    tap(ui::Rectangle);
    const auto at=[&](float x,float y) {
        return ui::Pt{app.whole.X+x*app.ratio,app.whole.Y+y*app.ratio};
    };
    app.down(at(477,79));app.move(at(595,389));app.up(at(595,389));
    save(render(),L"ThemeEditor");
    const auto marked=app.flatten();
    CHECK(std::find(marked.pixels.begin(),marked.pixels.end(),ink)!=marked.pixels.end());
    app.prefs.themeColor=ui::pine;
    render();
    CHECK(marked.pixels==app.flatten().pixels);
    app.invoke(ui::Close);app.invoke(ui::Discard);
    CHECK(app.mode==Mode::Home);
    app.prefs=before;
    CHECK(app.files.save(before));
    puts("Theme presets, contrast, icon, live preview, cancel, RGB, persistence and independent ink: PASS");
}
