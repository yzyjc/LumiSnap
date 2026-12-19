static void testSelectionZoom(App& app) {
    constexpr int w=1000,h=700;
    constexpr float dpi=1.25f;
    const RECT region{100,100,900,600};
    constexpr uint32_t inside=0xff315e69, outside=0xffdc9df7;
    auto desk=std::make_shared<Frame>(Frame{w,h,std::vector<uint32_t>(w*h,outside)});
    for(int y=region.top;y<region.bottom;++y)
        std::fill(desk->pixels.begin()+y*w+region.left,desk->pixels.begin()+y*w+region.right,inside);
    app.scale=app.dpi=dpi;
    app.beginOverlay(desk,{0,0,w,h},{100,100});
    app.invoke(ui::Magnify);
    CHECK(app.overlay && !app.picker.locked());
    app.down({80,80});
    app.invoke(ui::Magnify);
    CHECK(app.overlay && app.drag==Drag::Region);
    app.up({720,480});
    CHECK(app.picker.locked() && EqualRect(&app.crop,&region));
    app.monitorBox={0,0,w/dpi,h/dpi};
    renderTest(app,w,h,dpi);
    app.down({260,280});app.up({530,280});
    const Frame marked=app.flatten();
    CHECK(marked.width==800 && marked.height==500 && marked.pixels[250*800+400]!=inside);

    // Hit test the scaled toolbar on a narrow display, then follow the actual click.
    const auto button=std::find_if(app.hits.begin(),app.hits.end(),
        [](const ui::Hit& hit){return hit.id==ui::Magnify;});
    CHECK(button!=app.hits.end());
    const auto b=button->box;
    const ui::Pt p{b.X+b.Width/2,b.Y+b.Height/2};
    CHECK(app.hit(p)==ui::Magnify);
    app.down(p);app.up(p);
    CHECK(!app.overlay && app.muted.empty() && app.mode==Mode::Editor && app.zoomed && app.factor==2);
    CHECK(app.dirty && app.source==desk && EqualRect(&app.editBounds,&region));
    CHECK(app.flatten().pixels==marked.pixels);
    app.invoke(ui::Undo);
    const auto restored=app.flatten();
    CHECK(std::all_of(restored.pixels.begin(),restored.pixels.end(),[=](uint32_t c){return c==inside;}));
    app.invoke(ui::Redo);
    CHECK(app.flatten().pixels==marked.pixels);

    renderTest(app,1120,760,1);
    app.invoke(ui::Crop);
    app.down({330,180});app.up({720,460});
    CHECK(app.crop.left>region.left && app.crop.right<region.right);
    app.invoke(ui::Reset);
    CHECK(EqualRect(&app.crop,&region) && app.flatten().pixels==marked.pixels);
    app.invoke(ui::Close);
    CHECK(app.pendingExit==ui::Close);
    app.invoke(ui::Discard);
    CHECK(!app.source && app.mode==Mode::Home);
    puts("Selection magnifier / narrow toolbar, crop boundaries and ink history: PASS");
}
