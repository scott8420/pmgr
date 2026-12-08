#include "Shell.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"

#include <giomm/simpleactiongroup.h>
#include <glibmm/variant.h>

// Shell_bindings.cpp -- BINDINGS. The win.* actions and the parameterised
// recents group. Keys come from core::shortcut_registry() (App wires them).

namespace pmgr {

void Shell::bind_actions() {  // bindings: actions + recents group
    add_action("open",      sigc::mem_fun(*this, &Shell::on_open));
    add_action("about",     sigc::mem_fun(*this, &Shell::on_about));
    add_action("shortcuts", sigc::mem_fun(*this, &Shell::on_shortcuts));
    add_action("colour",    sigc::mem_fun(*this, &Shell::on_colour));
    add_action("quit",      [this]() { close(); });

    // win.page('printers' | 'preview'): Ctrl+1 / 2. (s053: Dust jacket page removed.)
    add_action_with_parameter("page", Glib::Variant<Glib::ustring>::variant_type(),
        [this](const Glib::VariantBase& v) {
            m_stack.set_visible_child(Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(v).get());
        });

    // recents.open(<path>) carries each entry's path as its target, so one
    // action serves every row (the Cairn / Curvz parameterised-action shape).
    auto group = Gio::SimpleActionGroup::create();
    group->add_action_with_parameter(
        "open", Glib::Variant<Glib::ustring>::variant_type(),
        [this](const Glib::VariantBase& param) {
            on_recent_open(Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(param).get());
        });
    m_recents_clear = Gio::SimpleAction::create("clear");
    m_recents_clear->signal_activate().connect([this](const Glib::VariantBase&) { on_recent_clear(); });
    group->add_action(m_recents_clear);
    insert_action_group("recents", group);

    m_recents = core::load_recents(m_recents_file);
    if (auto lg = log::get(log::Area::Recents))
        lg->info("loaded {} recent(s) from '{}'", m_recents.size(), m_recents_file);
}

}  // namespace pmgr
