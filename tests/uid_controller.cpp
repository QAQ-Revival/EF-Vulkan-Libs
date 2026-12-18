#include "uid/controller.h"
#include <iostream>

using namespace ef::uid;
#define CHECK(x) do { if (!(x)) { std::cerr<<"line "<<__LINE__<<": " #x "\n";return 1; } } while (0)

struct FakeScene : Scene {
    struct Label {
        Target kind;
        Display state;
        bool alive=true,visible=true,fail=false;
    };
    Label labels[4]={{Target::Watermark,{11,false}},{Target::Menu,{0,true}},
                     {Target::Card,{24,false},true,false},{Target::Other,{8,false}}};
    unsigned changes{},handles{},searches{};
    Object find(Target t) override {
        ++searches;
        for (auto &l:labels) if (l.alive && l.visible && l.kind==t) return &l;
        return nullptr;
    }
    Target identify_object(Object o) override {return static_cast<Label *>(o)->kind;}
    Weak watch(Object o) override {++handles;return Weak(static_cast<Label *>(o)-labels+1);}
    bool resolve(Weak h,Object &o) override {o=labels[h-1].alive?&labels[h-1]:nullptr;return true;}
    void release(Weak) override {--handles;}
    bool active(Object o) override {return static_cast<Label *>(o)->visible;}
    bool read(Object o,Display &state) override {state=static_cast<Label *>(o)->state;return true;}
    bool change(Object o,Display,Display next) override {
        ++changes;
        auto &l=*static_cast<Label *>(o);
        l.state.limit=next.limit;
        if (l.fail) return false;
        l.state=next;
        return true;
    }
};

int observation_windows() {
    FakeScene s;
    auto &menu=s.labels[1],&card=s.labels[2];
    menu.visible=false;
    menu.state={12,false};
    Controller c;
    ObservationWindow window;
    const Settings hide{7,7};
    const auto request=hide.bits();
    window.select(request);
    const auto first=window.request();
    c.frame(s,hide,1);
    CHECK(window.record(first,c.observation()));
    // Both pages open and close between two render-thread reports.
    for (auto *page:{&menu,&card}) {
        page->visible=true;
        c.before_mesh(s,page);
        CHECK(window.record(first,c.observation()));
        page->visible=false;
        c.before_mesh(s,page);
        CHECK(window.record(first,c.observation()) && c.controlled()==1);
    }
    window.select(request); // Same selection on reload.
    CHECK(window.request()==first && (window.snapshot().masks==Observation{7,7,0}));
    const auto previous=window.select(7);
    CHECK(previous.request==first && previous.masks.seen==7 && window.snapshot().masks==Observation{});
    menu.visible=card.visible=true;
    c.frame(s,{7,0},2);
    CHECK(window.record(window.request(),c.observation()));
    CHECK((window.snapshot().masks==Observation{7,0,7}));
    c.frame(s,{7,0},3);
    CHECK(!c.observation().restored && window.snapshot().masks.restored==7);
    window.select(request);
    CHECK(!window.record(first,previous.masks)); // Delayed callback after A -> B -> A.
    CHECK(window.snapshot().masks==Observation{});

    menu.state={0,false};
    card.state={19,true};
    c.frame(s,hide,4);
    CHECK((c.observation()==Observation{7,7,0}));
    c.frame(s,{7,0},5);
    CHECK((c.observation()==Observation{7,0,1})); // Empty / culled at entry.
    c.frame(s,hide,6);
    s.labels[0].state={18,false}; // Already restored by the page.
    c.frame(s,{},7);
    CHECK(!c.observation().restored && !c.tracking());
    return 0;
}

int main() {
    if (observation_windows()) return 1;
    const auto names=parse_names("[names]\nmenu=show\ncard=hide\n");
    CHECK(names.valid && names.controlled==24 && names.hidden==16);
    CHECK(!parse_names("[uid]\nmenu=show\ncard=hide").valid);
    CHECK(!parse_names("[names]\nmenu=show\ncard=hide\nwatermark=inherit").valid);
    CHECK(!parse_names("[names]\nmenu=show\nmenu=hide\ncard=show").valid);
    CHECK(read_names("uid-nonexistent").controlled==0);
    ObservationWindow active;
    const Settings all{31,21};
    active.select(all.bits());
    auto request=active.request();
    CHECK(Settings::decode(request.settings())==all);
    CHECK(active.record(request,{31,21,10}));
    CHECK((active.snapshot().masks==Observation{31,21,10}));
    active.select(names.bits());
    CHECK(!active.record(request,{7,7,0}) && Settings::decode(active.request().settings())==names);
    auto mixed=parse_settings("\xef\xbb\xbf[uid]\r\nwatermark=hide\nmenu = show\n; note\ncard=inherit\n");
    CHECK(mixed.valid && mixed.controlled==3 && mixed.hidden==1);
    CHECK(!parse_settings("[uid]\nmenu=hide\nmenu=show").valid);
    CHECK(!parse_settings("[uid]\ncard=show\nname=hide").valid);
    CHECK(!parse_settings("[uid]\ncard=2").valid);
    CHECK(!parse_settings("[uid]\ncard=show").valid);
    CHECK(!parse_settings("[uid]\nwatermark=hide\ncard=show\nmenu=hide\n;\xff").valid);
    CHECK(read_settings("uid-nonexistent").controlled==0);
    FakeScene s;
    auto &[hud,menu,card,other]=s.labels;
    Controller c;
    c.frame(s,{},0);
    CHECK(!s.searches && !s.handles);
    c.frame(s,mixed,1);
    CHECK(c.controlled()==3 && hud.state.culled && menu.state.culled);
    CHECK(hud.state.limit==0 && menu.state.limit==0 && s.changes==1);
    c.frame(s,mixed,2);
    CHECK(s.changes==1 && s.searches==2);
    Settings hide{7,7};
    c.frame(s,hide,10);
    card.visible=true;
    c.before_mesh(s,&card);
    c.before_mesh(s,&other);
    CHECK(c.controlled()==7 && card.state.limit==0 && other.state.limit==8);
    card.state.limit=35;
    c.before_mesh(s,&card);
    c.frame(s,{7,0},20);
    CHECK(card.state.limit==35 && !card.state.culled && menu.state.limit==0 && menu.state.culled);
    CHECK(hud.state.limit==11 && !hud.state.culled);
    card.fail=true;
    c.frame(s,hide,21);
    CHECK(c.controlled()==3 && c.observation().hidden==3);
    card.fail=false;
    c.frame(s,hide,22);
    CHECK(c.controlled()==7);
    card.visible=false;
    c.before_mesh(s,&card);
    CHECK(c.controlled()==3);
    card.visible=true;
    c.before_mesh(s,&card);
    CHECK(c.controlled()==7);
    menu.kind=Target::Other;
    menu.state={71,false};
    c.before_mesh(s,&menu);
    CHECK(c.controlled()==5 && menu.state.limit==71 && !menu.state.culled);
    menu.kind=Target::Menu;
    c.before_mesh(s,&menu);
    hud.alive=false;
    c.frame(s,hide,23);
    CHECK(c.controlled()==6);
    card.kind=Target::Other;
    c.frame(s,hide,24);
    CHECK(c.controlled()==2 && card.state.limit==35 && !card.state.culled && !c.observation().restored);
    other.kind=Target::Menu;
    c.before_mesh(s,&other);
    menu.visible=false;
    c.before_mesh(s,&menu);
    CHECK(c.controlled()==2 && other.state.culled);
    c.frame(s,{},2300);
    CHECK(c.controlled()==0 && !s.handles && other.state.limit==8 && !other.state.culled);
}
