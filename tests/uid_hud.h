#pragma once
bool hud_visibility() {
    World w;
    auto &s=w.scene;
    CHECK(s.discover(&w));
    Node parent{u"UINode"},root{u"UIRoot",&parent},other{u"UIRoot"},next{u"UIRoot",&parent};
    other.hasGroup=next.hasGroup=true;
    w.open={&other,&root};
    HudVisibility hud;
    CHECK(hud.update(s,true,1)==HudStatus::Unavailable && !w.writes);
    root.hasGroup=true;
    root.alpha=.55f;
    CHECK(hud.update(s,true,280)==HudStatus::Hidden && !root.alpha && other.alpha==1);
    CHECK(hud.update(s,true,281)==HudStatus::Hidden && w.writes==1);
    root.alpha=.75f;
    CHECK(hud.update(s,true,302)==HudStatus::Hidden && w.writes==2);
    w.fault=s.methods.setAlpha;
    CHECK(hud.update(s,false,303)==HudStatus::Pending && hud.tracking());
    w.fault=nullptr;
    CHECK(hud.update(s,false,304)==HudStatus::Restored && root.alpha==.75f && !hud.tracking());
    CHECK(hud.update(s,true,310)==HudStatus::Hidden);
    w.open={&next};
    CHECK(hud.update(s,true,610)==HudStatus::Restored && root.alpha==.75f);
    CHECK(hud.update(s,true,611)==HudStatus::Hidden && next.alpha==0);
    next.alpha=.25f;
    CHECK(hud.update(s,false,612)==HudStatus::Idle && next.alpha==.25f);
    next.alpha=0;
    CHECK(hud.update(s,true,620)==HudStatus::Unavailable);
    CHECK(hud.update(s,false,621)==HudStatus::Idle && next.alpha==0);
    next.alpha=1;
    CHECK(hud.update(s,true,625)==HudStatus::Hidden);
    next.alive=false;
    CHECK(hud.update(s,false,626)==HudStatus::Idle && !hud.tracking() && w.handles.empty());
    CHECK(!w.badCall);
    w.classes[8].methods[0].result=Int;
    CHECK(s.discover(&w) && !s.hud_group());
    return true;
}

bool hud_input() {
    namespace fs=std::filesystem;
    const auto dir=fs::absolute("hud-input-case"),mods=dir/"Mods";
    fs::create_directories(mods);
    const auto path=dir/"ef-vulkan-options.ini";
    std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,menu\nentry=controls.ini\n";
    std::ofstream(mods/"controls.efvk")<<R"ini([Constants]
global $a=0
[NativeMenuMain]
active=1
design=1000,500
toggle=f7
button=1,50,50,100,80,none,NativeActionSet
[NativeActionSet]
cycle=$a,2
[KeyTest]
key=no_modifiers vk_f6
$a=1
)ini";
    ef::Scripts scripts;
    scripts.load(mods);
    CHECK(scripts.stats().nativeEntries && !scripts.stats().invalid);
    std::ostringstream log;
    HudShortcut hud;
    for (auto key:{"f6","f7","f10","f8\nhud_key=f8","off"}) {
        std::ofstream(path)<<"[native]\nhud_key="<<key<<"\n";
        scripts.load(mods);
        hud.configure(scripts,log);
        CHECK(!hud.enabled());
    }
    CHECK(log.str().find("conflict key=f6")!=std::string::npos);
    CHECK(log.str().find("conflict key=f7")!=std::string::npos);
    std::ofstream(path)<<"[native]\nhud_key=f7\nmenu=off\n";
    scripts.load(mods);
    hud.configure(scripts,log);
    CHECK(hud.enabled());
    std::ofstream(path)<<"[native]\nhud_key=f8\n";
    scripts.load(mods);
    hud.configure(scripts,log);
    CHECK(hud.enabled());
    World w;
    auto &s=w.scene;
    CHECK(s.discover(&w));
    Node parent{u"UINode"},root{u"UIRoot",&parent};
    root.hasGroup=true;
    w.open={&root};
    ef::Frame frame;
    bool down=true,cancel=false;
    frame.pressed=[&](std::string_view key) {
        return key=="f8"?down:key=="escape"?cancel:key=="no_modifiers";
    };
    auto step=[&](unsigned t,bool hold) {
        down=hold;
        hud.sample(frame,t);
        hud.canvas(s,t);
        return hud.hiding() && !root.alpha;
    };
    CHECK(!step(1,true) && !step(2,false) && step(3,true));
    frame.focused=false;
    CHECK(!step(4,true) && root.alpha==1);
    frame.focused=true;
    CHECK(!step(5,true) && !step(6,false) && step(7,true));
    cancel=true;
    CHECK(!step(8,true) && root.alpha==1);
    cancel=false;
    CHECK(!step(9,false) && step(10,true));
    hud.canvas(s,300);
    CHECK(root.alpha==1 && !hud.hiding());
    CHECK(step(301,true));
    hud.configure(scripts,log);
    CHECK(!step(302,true) && root.alpha==1 && !w.badCall && w.handles.empty());
    return true;
}
