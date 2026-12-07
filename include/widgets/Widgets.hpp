#pragma once
#include "widgets/Named.hpp"

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/spinbutton.h>
#include <gtkmm/dropdown.h>
#include <gtkmm/entry.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/overlay.h>
#include <gtkmm/revealer.h>
#include <gtkmm/scale.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stack.h>
#include <gtkmm/stacksidebar.h>
#include <gtkmm/textview.h>

// The wrapper aliases. Widen on demand, not for symmetry (CANON). Each line is
// the whole cost of making a GTK widget name-mandatory in pmgr's app code.
namespace pmgr::widgets {

using Box            = Named<Gtk::Box>;
using Button         = Named<Gtk::Button>;
using DropDown       = Named<Gtk::DropDown>;   // s002: the printer picker
using CheckButton    = Named<Gtk::CheckButton>; // s004: borderless
using DrawingArea    = Named<Gtk::DrawingArea>; // s004: the sheet preview
using SpinButton     = Named<Gtk::SpinButton>;  // s004: placement distances, scale
using Entry          = Named<Gtk::Entry>;
using Image          = Named<Gtk::Image>;
using Label          = Named<Gtk::Label>;
using ListBox        = Named<Gtk::ListBox>;
using MenuButton     = Named<Gtk::MenuButton>;
using Overlay        = Named<Gtk::Overlay>;
using Revealer       = Named<Gtk::Revealer>;
using Scale          = Named<Gtk::Scale>;
using ScrolledWindow = Named<Gtk::ScrolledWindow>;
using Stack          = Named<Gtk::Stack>;
using StackSidebar   = Named<Gtk::StackSidebar>;
using TextView       = Named<Gtk::TextView>;   // s002: the demo document

}  // namespace pmgr::widgets
