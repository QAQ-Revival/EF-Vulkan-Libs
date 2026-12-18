#include "machine.h"
#include <algorithm>

namespace ef::script {
void Machine::update_menus() {
    auto legacy=program.names.find("$\\local\\modularmenufocus\\owner");
    const bool occupied=legacy!=program.names.end() && read(legacy->second)!=0;
    ef::menu::Input event;
    event.frame=frameNo;
    event.viewport={float(frame.width),float(frame.height)};
    event.cursor={frame.cursorX,frame.cursorY};
    event.pressed=frame.pressed;
    event.time=frame.time;
    event.scalar=[&](Id id){return eval(id);};
    event.focused=frame.focused;
    const auto begin=menu.size();
    for (auto &panel:program.menus) {
        budget=500000;
        try {
            if (panel.held) set(std::exchange(panel.held,0),0.f);
            event.active=options.menu && !occupied && eval(panel.enabled)!=0;
            event.character=event.active && (!panel.character || eval(panel.character)!=0);
            auto &values=panel.values;
            values.clear();
            event.fields=[&]() -> std::span<const float> {
                values.reserve(panel.variables.size());
                for (auto id:panel.variables) values.push_back(read(id));
                return values;
            };
            event.commit=[&](const menu::Changes &changes,std::span<const menu::Id> commands) {
                struct Transaction {
                    Machine &vm;
                    bool failed=true;
                    ~Transaction() {vm.finish_values(failed);vm.menuTransaction=false;}
                } transaction{*this};
                menuTransaction=true;
                for (auto edit:changes.writes) set(panel.variables.at(edit.field),edit.value);
                for (auto command:commands) run(command);
                for (size_t i=0;i<panel.variables.size();++i) values[i]=read(panel.variables[i]);
                transaction.failed=false;
                return true;
            };
            auto result=panel.controller.update(event,menuFocus,values);
            if (!result.changes.valid) throw Fault{"invalid native menu action"};
            for (auto edit:result.changes.writes) set(panel.variables.at(edit.field),edit.value);
            if (result.heldField!=menu::none) {
                const auto id=panel.variables.at(result.heldField);
                if (result.open && std::any_of(result.items.begin(),result.items.end(),[](const auto &i){return i.dragging;}))
                    panel.held=id;
                else set(id,0.f);
            }
            // A shortcut can transfer focus to a different menu in this
            // frame. Only its controls should cover the legacy overlay.
            if (result.open) menu.resize(begin);
            for (const auto &item:result.items) {
                if (menu.size()>=4096) break;
                View image;
                if (item.image!=ef::menu::none) {
                    image=view(item.image).record();
                    if (!image.data || !image.data->image) continue;
                }
                auto &quad=menu.emplace_back();
                quad.widget=true;
                quad.image=std::move(image);
                quad.count=4;
                auto &p=quad.params;
                const auto &r=item.normalized;
                p[0]=r.x;p[1]=r.y;p[2]=r.width;p[3]=r.height;
                p[4]=quad.image.data?1.f:0.f;
                p[5]=item.highlighted || item.dragging?1.f:0.f;
                p[6]=item.enabled?1.f:0.f;
                p[7]=item.fraction.value_or(-1.f);
                p[8]=item.uv.x;p[9]=item.uv.y;p[10]=item.uv.width;p[11]=item.uv.height;
            }
        } catch (const Fault &e) {
            panel.controller.hide(menuFocus);
            record_fault(e.what);
        }
    }
    // A later shortcut can take ownership from an earlier panel. Publish
    // only after every controller has settled, before the post lists run.
    for (auto &panel:program.menus) {
        const auto status=panel.controller.status(menuFocus);
        if (!status.open && panel.held) {
            set(std::exchange(panel.held,0),0.f);
            panel.controller.hide(menuFocus);
        }
        if (!program.stats.features.menuState) continue;
        const std::array<float,6> values{float(status.open),float(status.page),float(status.held),
                                         float(status.usingPad),status.pad.x,status.pad.y};
        for (size_t i=0;i<values.size();++i) {
            const auto id=panel.outputs[i];
            if (id && !program.symbols[id].persist) set(id,values[i]);
        }
    }
}
} // namespace ef::script
