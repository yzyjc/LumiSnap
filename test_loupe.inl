static void testLoupe(App& app) {
    constexpr int w=1280,h=800;
    const RECT desktop{-w,-150,0,h-150};
    auto frame=std::make_shared<Frame>(Frame{w,h,std::vector<uint32_t>(w*h)});
    for(int y=0;y<h;y++)for(int x=0;x<w;x++)
        frame->pixels[y*w+x]=0xff000000u | ((x&255)<<16) | ((y&255)<<8) | ((x+y)&255);
    auto sample=[&](const Frame& screen,int dx=0,int dy=0) {
        const auto p=app.loupeAt(app.cursor);
        const LONG x=(p.image.left+p.image.right)/2+dx*p.cell;
        const LONG y=(p.image.top+p.image.bottom)/2+dy*p.cell;
        CHECK(p.cell>=3 && x>=0 && x<screen.width && y>=0 && y<screen.height);
        return screen.pixels[y*screen.width+x];
    };
    for(const float scale:{1.f,1.25f,1.5f,1.75f,2.f}) {
        auto point=[&](int x,int y){return Pt{x/scale,y/scale};};
        app.scale=app.dpi=scale;
        app.beginOverlay(frame,desktop,{430,290});
        app.monitorBox={0,0,w/scale,h/scale};
        auto render=[&](){return renderTest(app,w,h,scale);};
        for(const auto& corner:{POINT{0,0},POINT{w-1,0},POINT{0,h-1},POINT{w-1,h-1}}) {
            app.move(point(corner.x,corner.y));
            const auto pos=app.loupeAt(app.cursor);
            CHECK(!PtInRect(&pos.panel,corner) && pos.panel.left>=0 && pos.panel.top>=0 &&
                  pos.panel.right<=w && pos.panel.bottom<=h);
            CHECK(sample(render())==frame->pixels[corner.y*w+corner.x]);
        }
        app.move(point(430,290));
        auto partial=render();
        CHECK(sample(partial)==frame->pixels[290*w+430]);
        const auto old=app.loupeAt(app.cursor);
        app.move(point(490,297));
        const auto next=app.loupeAt(app.cursor);
        CHECK(next.image.left==old.image.left+60 && next.image.top==old.image.top+7);
        RECT clip{};
        UnionRect(&clip,&old.panel,&next.panel);
        const auto pad=int(std::ceil(scale*8));
        InflateRect(&clip,pad,pad);
        app.overlayPixels(partial.pixels.data(),w,h,&clip);
        {
            Gdiplus::Bitmap surface(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(partial.pixels.data()));
            Gdiplus::Graphics g(&surface);
            ui::Canvas c(g,app.hits,0,w,h,scale);
            g.SetClip(ui::Box{clip.left/scale,clip.top/scale,(clip.right-clip.left)/scale,(clip.bottom-clip.top)/scale});
            app.render(c);
        }
        CHECK(partial.pixels==render().pixels);
        CHECK(sample(partial)==frame->pixels[297*w+490]);
        app.down(point(200,150));
        app.move(point(680,468));
        auto moving=render();
        CHECK(sample(moving)==frame->pixels[467*w+679]);
        CHECK(sample(moving,-1,-1)==frame->pixels[466*w+678]);
        CHECK(sample(moving,1,1)!=frame->pixels[468*w+680]);
        app.up(point(680,468));
        CHECK(app.picker.locked());
        const auto flat=app.flatten();
        CHECK(flat.width==480 && flat.height==318 && flat.pixels.back()==sample(moving));
        for(int y=0;y<flat.height;++y)
            CHECK(std::equal(flat.pixels.begin()+y*flat.width,flat.pixels.begin()+(y+1)*flat.width,
                             frame->pixels.begin()+(y+150)*w+200));
        app.monitorBox={0,0,w/scale,h/scale};
        auto locked=render();
        CHECK(sample(locked)!=sample(moving));
        app.down(point(679,467));app.move(point(810,520));
        CHECK(sample(render())==frame->pixels[520*w+810]);
        app.abortDrag();
        CHECK(app.flatten().pixels==flat.pixels);
        app.invoke(ui::Close);
        CHECK(app.mode==Mode::Home);
    }
    // In a mirrored photo the right neighbor in the loupe is the previous
    // source pixel. The final crop must include exactly the highlighted corner.
    app.mode=Mode::Preview;
    app.edit(frame,true);
    app.invoke(ui::Mirror);
    app.invoke(ui::Crop);
    renderTest(app,1320,976,1);
    CHECK(app.ratio==1);
    const Pt p{app.visible.X+400,app.visible.Y+275};
    app.move(p);
    auto hovered=renderTest(app,1320,976,1);
    CHECK(sample(hovered)==frame->pixels[275*w+w-401]);
    CHECK(sample(hovered,1,0)==frame->pixels[275*w+w-402]);
    // Check a diagonal neighbor clear of both arms of the reticle.
    CHECK(sample(hovered,1,1)==frame->pixels[276*w+w-402]);
    app.down(p);
    const Pt end{p.X+180,p.Y+120};
    app.move(end);
    auto cropped=renderTest(app,1320,976,1);
    app.up(end);
    const auto result=app.flatten();
    CHECK(result.width==180 && result.height==120 && result.pixels.back()==sample(cropped));
    app.invoke(ui::Close);app.invoke(ui::Discard);
    CHECK(app.mode==Mode::Home);
    puts("Loupe / exact pixels, DPI, edge avoidance, partial repaints, selection, export and mirrored crops: PASS");
}
