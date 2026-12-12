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

int main() {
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
    CHECK(c.controlled()==3);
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
    CHECK(c.controlled()==2 && card.state.limit==35 && !card.state.culled);
    other.kind=Target::Menu;
    c.before_mesh(s,&other);
    menu.visible=false;
    c.before_mesh(s,&menu);
    CHECK(c.controlled()==2 && other.state.culled);
    c.frame(s,{},2300);
    CHECK(c.controlled()==0 && !s.handles && other.state.limit==8 && !other.state.culled);
}
