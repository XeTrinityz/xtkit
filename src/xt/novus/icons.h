#pragma once

// The kit's glyphs. Vector paths on a 24 grid, drawn straight to a draw list, so they're sharp at any size and need no
// art from the game. A game texture can stand in for one wherever an IconRef is taken.

#include <imgui.h>

#include <span>
#include <string_view>

#include "xt/ui/icons.h"

namespace xt::novus {

enum class Icon {
    None = 0,

    // Navigation
    Home,
    Sparkles,
    Sliders,
    Cog,
    Gallery,
    Terminal,
    Pulse,
    Grid,
    List,
    Menu,

    // Chrome
    Close,
    Minus,
    Plus,
    Search,
    ChevronUp,
    ChevronDown,
    ChevronRight,
    ChevronLeft,
    ArrowLeft,
    ArrowRight,
    ArrowUp,
    ArrowDown,
    Check,
    Filter,
    Sort,

    // Status
    Info,
    CheckCircle,
    Warning,
    XCircle,
    Shield,
    Lock,
    Unlock,
    Eye,
    EyeOff,
    Bell,

    // Actions
    User,
    Users,
    SignOut,
    Refresh,
    Save,
    Download,
    Pencil,
    Trash,
    Copy,
    Play,
    Pause,
    Power,
    Link,
    Folder,

    // Things in a game
    Bolt,
    Star,
    Flame,
    Heart,
    Crosshair,
    Package,
    Map,
    MapPin,
    Globe,
    Clock,
    Sun,
    Moon,
    Cloud,
    Wind,
    Car,
    Fuel,
    Wrench,
    Key,
    Flag,
    Coin,
    Gift,
    Compass,
    Camera,
    Move,
    Gauge,
    Battery,
    Skull,
    Bike,
    Boat,
    Tent,
    Cabin,
    Bunker,
    Signpost,
    Tree,
    Hive,
    Bug,
    Paw,
    Swords,
    Bullet,
    Medkit,
    Flask,
    Backpack,
    Hammer,
    Paint,
    Book,
    Chat,
    Trophy,
    Footsteps,
    Handshake,
    SkillTree,
    Rank,
    Medal,
    Infinity,
    Chart,
    Hourglass,
    Calendar,
    Clipboard,
    Envelope,
    Bookmark,
    Pin,
    Cassette,
    Microphone,
    Radio,
    Beacon,
    Mute,
    Jump,
    Road,
    Storm,
    Campfire,
    Wolf,
    Horde,
    Helicopter,
    Crate,
    Toolbox,
    Binoculars,
    Flashlight,
    Pistol,
    Silencer,
    Rifle,
    Magazine,
    Molotov,
    Trap,
    Syringe,
    Engine,
    Exhaust,
    FuelTank,
    Frame,
    Tyre,
    Suspension,
    Nitrous,
    Saddlebag,
    Headlight,
    Handlebars,
    Jerrycan,
    SprayCan,
    Decal,
    Ring,
    Amulet,
    Helmet,
    Mask,
    Monolith,
    Chest,
    Door,
    Prism,
    Shard,
    Relic,
    Dna,
    Scroll,
    Ghost,
    Wings,
    Saucer,
    Alien,
    Raygun,
    Cow,
    Brain,
    Jetpack,
    Probe,
    Psychic,
    Abduct,
    Hologram,
    Turret,
    Smg,
    Shotgun,
    Sniper,
    Launcher,
    Revolver,
    Taser,
    Grenade,
    Flashbang,
    Ninebang,
    Gas,
    PepperSpray,
    BatteringRam,
    BallisticShield,
    BreachingCharge,
    DoorWedge,
    Lockpick,
    BodyArmor,
    TacticalHelmet,
    Knife,
    Ammo,
    Keyboard,
    Monitor,
    Gamepad,
    Mouse,

    _Count
};

// A glyph's name as a mod writes it, like "map-pin", and the group the gallery files it under.
struct IconName {
    std::string_view name;
    Icon icon;
    std::string_view group;
};

// Every name, one per glyph, in gallery order.
std::span<const IconName> IconNames();
// The glyph for a name, or Icon::None for one the kit doesn't have. A few common other names work too, like "zap".
Icon IconNamed(std::string_view name);

// A glyph with an optional game texture in front of it. The texture wins once it's loaded.
struct IconRef {
    Icon fallback = Icon::None;
    xt::ui::icons::Icon game{};

    constexpr IconRef() = default;
    constexpr IconRef(Icon f, xt::ui::icons::Icon g = {}) : fallback(f), game(g) {}

    [[nodiscard]] constexpr bool Empty() const { return fallback == Icon::None && !game; }
};

// The glyphs the shell itself asks for, by what they mean there.
namespace icons {
inline constexpr IconRef Search{Icon::Search};
inline constexpr IconRef Info{Icon::Info};
inline constexpr IconRef Hint{Icon::Info};
inline constexpr IconRef Success{Icon::CheckCircle};
inline constexpr IconRef Warning{Icon::Warning};
inline constexpr IconRef Error{Icon::XCircle};
inline constexpr IconRef Cancel{Icon::XCircle};
inline constexpr IconRef Previous{Icon::ChevronLeft};
inline constexpr IconRef Next{Icon::ChevronRight};
inline constexpr IconRef Close{Icon::Close};
inline constexpr IconRef Minimise{Icon::Minus};
inline constexpr IconRef Lock{Icon::Lock};
inline constexpr IconRef Refresh{Icon::Refresh};
inline constexpr IconRef Save{Icon::Save};
inline constexpr IconRef Copy{Icon::Copy};
inline constexpr IconRef Timer{Icon::Clock};
}  // namespace icons

// Centred in a size x size box. The game texture when it's loaded, else the glyph. `weight` only thickens the glyph.
void DrawIconRef(ImDrawList* dl, const IconRef& ref, ImVec2 centre, float size, ImU32 col,
                 float weight = 1.f);

// Fills a size x size box from its top left. A weight of 1 is the designed stroke.
void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 pos, float size, ImU32 col, float weight = 1.f);

// The same, placed by its centre.
void DrawIconCentred(ImDrawList* dl, Icon icon, ImVec2 centre, float size, ImU32 col,
                     float weight = 1.f);

// The kit's mark, filling a size x size box, shaded from one colour to the other.
void DrawBrandMark(ImDrawList* dl, ImVec2 centre, float size, ImU32 from, ImU32 to);

}  // namespace xt::novus
