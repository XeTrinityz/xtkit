#pragma once

// The widget set. Each widget reserves a rect, runs its behaviour, animates and draws, with every
// colour, radius and gap taken from T(). ImGui only supplies input, hit testing, the draw list and
// InputText. Pages shouldn't use ImGui's stock widgets, and sizes come from T() or Px() rather than
// bare pixels, because the theme is re-resolved against the viewport every frame.

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

#include "xt/novus/support.h"
#include "xt/novus/icons.h"
#include "xt/novus/theme.h"

namespace xt::novus {

// Text
void Heading(const char* text);                  // type.h1, bold ink
void Subheading(const char* text);               // type.h2, bold ink
void Text(const char* text);                     // type.body, ink
void Muted(const char* text);                    // type.small, inkMute
void Faint(const char* text);                    // type.small, inkFaint

// All-caps letterspaced label for card section titles. It spaces itself above and below,
// so don't follow it with a Spacer.
void Overline(const char* text);

// What Overline claims vertically. Only ListSectionRow needs it.
[[nodiscard]] float OverlineHeight();

// One line of small text centred on the midline of the control beside it. Use these rather than
// a Spacer plus Faint(), which centres the em box and picks up an extra ItemSpacing.y.
// `width` is both the clip width and the claimed width, so SameLine after it lands at a fixed x.
// 0 measures the text.
void FaintOnRow(const char* text, float width = 0.f);
void MutedOnRow(const char* text, float width = 0.f);

// Height of one line of Text() or Muted()/Faint(), from the type size and line height.
// For sizing a block around text. To centre text on a control use FaintOnRow.
[[nodiscard]] float BodyLineHeight();    // Text()
[[nodiscard]] float SmallLineHeight();   // Muted(), Faint()

// Wrapped text. `width` of 0 means the content region.
// Faint() and Muted() are single line and ellipsise, so a sentence must go through one of these.
// MutedWrapped draws at inkFaint like Faint(), not at Muted()'s inkMute.
void TextWrapped(const char* text, float width = 0.f);
void MutedWrapped(const char* text, float width = 0.f);

// A strokeSoft hairline inset by the theme space.
void Divider();

// Vertical space from the theme scale. Use it instead of ImGui::Dummy.
void Spacer(float height);

// Buttons
enum class ButtonStyle {
    Primary,     // accent gradient and glow, one per screen
    Secondary,   // the plain button, a white fill with a hairline and a lit top
    Ghost,       // text only until hovered
    Subtle,      // the same as Secondary
    Danger,      // rose wash and hairline, rose ink
};

// `size` follows ImGui on both axes. 0 sizes to the content, -1 fills the content region,
// and -N leaves N-1 behind.
// A `value`, like a live count, sits on the right with the label on the left, when both fit whole.
bool Button(const char* label, ButtonStyle style = ButtonStyle::Secondary,
            ImVec2 size = ImVec2(0, 0), IconRef icon = {}, const char* value = nullptr);

// The height every inline control shares, so buttons, fields and dropdowns line up.
[[nodiscard]] float ControlHeight();

// Height of a bare dropdown or text field. It is a little shorter than ControlHeight, so size
// anything placed beside a bare field from this.
[[nodiscard]] float FieldHeight();

// The width Button() will size itself to, for callers that place it right-aligned or stop a
// label short of it. Use this rather than copying Button's padding.
[[nodiscard]] float ButtonWidth(const char* label, ButtonStyle style = ButtonStyle::Secondary,
                                bool hasIcon = false);

// A full-width button for a link, with its picture, `help` under the name and an arrow at the end.
bool LinkButton(const char* label, const char* help, IconRef icon);

// Square button holding one icon. `tint` of 0 uses the normal ink ramp. Anything else draws the
// glyph flat in that colour.
bool IconButton(const char* id, IconRef icon, const char* tooltip = nullptr, float size = 0.f,
                ImU32 tint = 0);

// Copy feedback. A copy control swaps its glyph for a tick for about a second, because a toast
// lands in the corner away from the button. One slot only, so a second copy ends the first tick.

// Start the tick on `id`. Call it where the copy actually happens.
void CopyFlash(ImGuiID id);

// True while `id`'s tick is running.
[[nodiscard]] bool CopyFlashing(ImGuiID id);

// IconButton that copies `text` to the clipboard and runs its own tick in the ok colour.
// Returns true on the press. The caller still raises the toast.
bool CopyButton(const char* id, const char* text, const char* tooltip = nullptr, float size = 0.f);

// Inputs

// `expanded`, when non-null, adds a disclosure caret between the label and the switch, so a
// feature's settings can be opened while it is off. Returns true only when the value changed.
// A caret press flips `*expanded` and returns false.
bool Toggle(const char* label, bool* value, const char* description = nullptr,
            bool* expanded = nullptr);

// A row that only opens what's under it, like a part's own options. The label with its
// `description` under it, a `value` on the right such as what's fitted, and a caret. A press
// flips `*open`, and from the focus ring Left shuts it and Right opens it. Returns true when
// it changed. Draw what it opens after it, inside a Disclosure.
bool DisclosureRow(const char* label, bool* open, const char* description = nullptr,
                   const char* value = nullptr);

// The switch on its own, for widgets doing their own layout. Colours follow `on` and the thumb
// follows `slide`, which overshoots. Passing the same value for both just drops the overshoot.
// `hover` 0..1 lights it under the pointer.
void DrawSwitch(ImDrawList* dl, ImVec2 min, ImVec2 max, float on, float slide, float hover = 0.f);

// The plate behind what's picked, in a row of segments and in the browser's grid and list switch.
void DrawPicked(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius);

// Clicking the readout opens it for typing, so values between track stops are reachable.
// Enter commits clamped to the range, Escape reverts, clicking away commits.
// `minText` replaces the readout while the value sits at `lo`, for a bottom that means a mode
// like "Off". `def` is the declared default. When set, an arrow follows the name while the value
// is off it, and clicking that restores the default and returns true.
bool SliderFloat(const char* label, float* value, float lo, float hi,
                 const char* fmt = "%.2f", const char* minText = nullptr,
                 const float* def = nullptr, float step = 0.f);

// Small controls for a narrow pane, one line high with the name inside, so two can share a line.
// The widths are what each needs to show its name and value whole.
//
// A value to type.
bool TextCell(const char* label, std::string* value, float width);
[[nodiscard]] float TextCellWidth(const char* label, const char* value);
bool SwitchCell(const char* label, bool* value, float width);
[[nodiscard]] float SwitchCellWidth(const char* label);
// A count from `lo` to `most` on one line, with a track and a box to type in. `top` names one step
// past `most`, like Max, and gets a button.
bool CountLine(const char* label, int* value, int lo, int most, const char* top, float width);

// Whether the last slider submitted is being dragged this frame. Read it right after the slider.
// For values that change the slider's own layout, like the menu scale. Keep a draft while this is
// true and commit when it goes false, or the track moves under the pointer.
[[nodiscard]] bool SliderHeld();

// Whether the last row, button or field submitted has the keyboard focus ring. Read it right after
// it.
[[nodiscard]] bool RowFocused();
// The part of the last settings row the pointer is on, where a click does something else than on
// the rest of it.
enum class RowPart {
    Rest,
    Caret,    // opens what's under a toggle
    Value,    // a slider's box, to type in
    Action,   // the button from RowActionBegin
    Reset,    // the arrow after the name
    Keys,     // its hotkey's keycaps, or the faint one that sets it
};
[[nodiscard]] RowPart RowPartPointed();
// Whether that one is what the user is on: it has the ring, or with no ring up the pointer is on
// `min` to `max`. While keys are used the pointer only rests somewhere.
[[nodiscard]] bool RowPointed(ImVec2 min, ImVec2 max);

// Locks the settings rows drawn between the two calls. Each keeps its label at
// inkFaint, shows a lock and `reason` where its help would be, and dims only
// its control. The caller still drops the changes.
void RowLockBegin(const char* reason);
void RowLockEnd();
// Whether a row since the last RowLockBegin had to cut its reason short, so the caller can
// show it whole another way.
[[nodiscard]] bool RowLockCut();

// The next row is on and changes the game, so it's lit in the accent.
void RowLit(bool on);

// The next row shares its line with another. It takes at least `least` in height, and Left and
// Right move the focus ring off it when it's a switch. RowNaturalHeight is what the last row
// needs by itself, for the one beside it.
void RowPaired(float least);
[[nodiscard]] float RowNaturalHeight();

// For the dropdown, segment and labelled text rows drawn between the two calls. `off` is off the
// default, which puts the value in the accent and an arrow after the name. RowResetEnd says
// whether that was pressed.
void RowResetBegin(bool off);
bool RowResetEnd();

// The hotkey of the row, switch cell or button drawn between the two calls, as keycaps after its
// name. One with no keys that's `offered` a hotkey shows a faint keycap once the pointer rests on
// it. `waiting` isn't empty while the row waits for its key, and shows in the accent in their
// place. RowKeysEnd says whether the keycaps were pressed, which doesn't press the row.
void RowKeysBegin(std::vector<std::string> keys, bool offered, std::vector<std::string> waiting);
bool RowKeysEnd();
// What those keycaps take, gap included. 0 with no keys.
[[nodiscard]] float RowKeysRoom(const std::vector<std::string>& keys);

// Leads the settings rows drawn between the two calls with a picture, like an item's own art,
// in the ink of the row's label. With `keepRoom` a row with no picture leaves the same room, so
// the labels in a card where only some rows have one still line up.
void RowIconBegin(IconRef icon, bool keepRoom = false);
void RowIconEnd();

// For a widget that draws a row's label itself. The room the picture takes before text of
// `size`, gap included, and the picture drawn in it from `pos.x`, centred on `pos.y`. Zero and
// nothing outside RowIconBegin. In a locked row the picture fades with the control, so draw it
// after the label.
[[nodiscard]] float RowIconRoom(float size);
void DrawRowIcon(ImDrawList* dl, ImVec2 pos, float size, ImU32 col);

// Puts `help` under the label of the settings rows drawn between the two calls, for the rows
// that take no description of their own: a slider, a dropdown and a labelled text field. A
// slider or a dropdown only shows it when it fits in two lines beside the control.
// RowHelpEnd says whether the last row showed it, so the caller can put it in a tooltip when
// it didn't.
void RowHelpBegin(const char* help);
bool RowHelpEnd();

// Ends the Dropdown and Segmented rows drawn between the two calls with a square button
// holding `icon`, for a row whose value is what the button acts on, like a choice that runs.
// Enter on the row presses it too, in place of what the row does with Enter. RowActionEnd
// says whether it was pressed. `since` and `failed` are PressPulse's, for the button. `busy`
// spins in place of the icon while the row's job runs, and the button can't be pressed.
void RowActionBegin(IconRef icon, const char* tooltip = nullptr, float since = -1.f, bool failed = false,
                    bool busy = false);
bool RowActionEnd();

// The next Button spins where its value goes, for a job that's still running. The label keeps
// its place, so nothing moves when the spinner comes and goes.
void ButtonBusy();

// For the next slider: its typed box opens with `seed`, the value as the row shows it, and what
// was typed goes through `parse`. Nothing from `parse` leaves the value alone. Both only have to
// live until the slider is drawn. A null or empty `seed` opens with the bare number.
void SliderTyped(const char* seed, const std::function<std::optional<float>(std::string_view)>* parse);

// Answers a press on the last item: a wash and an edge over it that fade out in under a second.
// `since` is the seconds since it ran, and negative draws nothing. `failed` puts the edge in the
// warning colour, for a result that couldn't act.
void PressPulse(float since, bool failed = false);

// `fmt` is a printf pattern for the readout with its unit, like "%d ms". The edit box still takes
// a bare integer. Null means "%d".
bool SliderInt(const char* label, int* value, int lo, int hi, const char* minText = nullptr,
               const int* def = nullptr, const char* fmt = nullptr);

// Unbounded numeric field for a setting with no range. Drag to scrub by `step`, click without
// dragging to type.
bool NumberField(const char* label, float* value, float step = 0.1f,
                 const char* fmt = "%.2f");

// Read-only full-width colour band with the hex and opacity written across it. For colours the
// panel can't write back. Writable colours use ColorPicker.
// `note` is a state word at the right edge. `height` of 0 takes the default band.
void ColorPreview(ImU32 color, const char* note = nullptr, float height = 0.f);

// The same band, but pressing it opens a picker with an SV square, hue and opacity tracks, the hex
// and the tile hues as presets. It sits beside the channel sliders rather than replacing them.
// `rgba` is read every frame and written only when the user moves something, so opening and
// closing over an HDR value outside 0..1 changes nothing. `hasAlpha` false leaves rgba[3] alone.
// `id` is never shown. It keeps two bands with the same colour from sharing one picker.
// Returns true on frames the colour changed.
bool ColorPicker(const char* id, float rgba[4], bool hasAlpha, const char* note = nullptr,
                 float height = 0.f);

// Segmented control for 2 to 4 exclusive options. `description` wraps under the label like
// Toggle's. Put a caveat about the row there rather than in a caption after it.
bool Segmented(const char* label, int* value, const char* const* names, int count,
               const char* description = nullptr);

// Whether a Segmented row drawn here can show every name whole, beside its label or under it.
// When it can't, like four long names in a narrow pane, use Dropdown.
[[nodiscard]] bool SegmentedFits(const char* const* names, int count);

// The same choice with no row around it, `SegmentedFieldWidth` wide, like in a card's header band. Left, Right and Enter
// work on it from the focus ring.
bool SegmentedField(const char* id, int* value, const char* const* names, int count);
[[nodiscard]] float SegmentedFieldWidth(const char* const* names, int count);

// Dropdown: for 5+ options, or when the labels are long.
bool Dropdown(const char* label, int* value, const char* const* names, int count);
bool Dropdown(const char* label, int* value, const std::vector<std::string>& names);

// The dropdown with no settings row, `width` wide (0 takes the available width). `id` is never
// shown, so use the "##name" form and pass a `tooltip` to name it.
// Inside a card header use CardPicker instead.
// An `icon` leads the text and says what the field is for, like a funnel on a filter. `iconTint` of 0
// uses the normal faint ink. `shown` is what the field says in place of the picked name, like when
// `*value` is -1 for none, and an empty one leaves only the icon.
bool DropdownField(const char* id, int* value, const char* const* names, int count,
                   float width = 0.f, const char* tooltip = nullptr, IconRef icon = {},
                   ImU32 iconTint = 0, const char* shown = nullptr);
bool DropdownField(const char* id, int* value, const std::vector<std::string>& names,
                   float width = 0.f, const char* tooltip = nullptr);
// The field width that shows `text` whole, chevron and padding included.
[[nodiscard]] float DropdownFieldWidth(const char* text, bool hasIcon = false);

// Text field. ImGui::InputText only supplies IME, selection, clipboard and undo. Its frame is
// drawn at alpha 0 and the visuals are drawn here. `clearable` puts a clear button at the right end
// while there is text.
bool TextField(const char* label, std::string* value, const char* placeholder = "",
               bool password = false, IconRef icon = {}, bool clearable = false);

// Full-width text field with a magnifier and a clear button. `note` shows at the right end while there
// is text, like how many it found.
bool SearchField(const char* id, std::string* value, const char* placeholder = "Search",
                 const char* note = nullptr);

// A card's own filter field above its list. It hides when `haveRows` is false so an empty state
// isn't pushed down, but stays while anything is typed so the filter can be cleared.
// Returns whether it drew, so the caller only spaces after it when it did.
bool CardFilter(const char* id, std::string* value, const char* placeholder, bool haveRows);

// A text field that submits on Enter and answers Tab and the arrow keys. The hooks run inside
// ImGui's input callback, because ImGui holds its own copy of the text while the field is active
// and an outside write would be lost. Return std::nullopt to leave the line alone. An empty
// string is a real answer.
struct CommandFieldHooks {
    // Tab. Gets the whole current line and returns its replacement.
    std::function<std::optional<std::string>(std::string_view current)> complete;
    // Up (-1, older) and Down (+1, newer).
    std::function<std::optional<std::string>(int direction)> recall;
};

// Returns true on the frame the line is submitted. `focus` takes the keyboard this frame.
bool CommandField(const char* id, std::string* value, const char* placeholder,
                  const CommandFieldHooks& hooks, bool focus = false, IconRef icon = {});

// The gap a settings row leaves below itself as part of its advance. Subtract it before placing
// a divider or heading after a row, or that item sits one gap too low.
[[nodiscard]] float SettingRowGap();

// Icon tile. A rounded gradient square with a white glyph and a glow in its own hue. It gives a
// section, card or row an identity without spending the accent colour.

// As a layout item at the cursor. `size` and `radius` of 0 take the card header defaults.
void IconTile(IconRef icon, Tile tone = Tile::Blue, float size = 0.f, float radius = 0.f);

// As a primitive for widgets doing their own layout. `lift` 0..1 grows the glyph on hover.
// `glyphFrac` is how much of the tile the glyph fills, 0 for the default. Atlas glyphs have baked
// margin, so they read about a fifth smaller than the fraction says.
void DrawIconTile(ImDrawList* dl, ImVec2 min, ImVec2 max, Tile tone, IconRef icon,
                  float radius = 0.f, float lift = 0.f, float glyphFrac = 0.f);

// Containers

// How a titled card draws its header. Leading puts an icon tile before the title and count.
// Centred puts the glyph inline with the title, centred in the band, for a card that is a panel
// in its own right.
enum class CardHeader { Leading = 0, Centred };

// A glass card. Always pair with CardEnd. The surface is drawn on Begin from last frame's height,
// which is recorded on End. A title adds the header band with a tile in `tone`,
// and `on` says how many of its rows are on beside it, or nothing at 0.
// `fixedHeight` is for a card filling a known box. It is right on its first frame and adds no
// trailing gap. A fixed card whose contents don't fit scrolls its own body, see CardOverflow.
// `topSlot` draws what must sit above the scroll region, like header actions and a browser card's
// filters. A clipping body is a child window below the band, so anything drawn after CardBegin
// would scroll away or be culled. The slot's height counts as chrome, so keep it shorter than the
// card. It runs synchronously, so lambdas may capture locals by reference.
void CardBegin(const char* title = nullptr, IconRef icon = {}, Tile tone = Tile::Blue,
               int on = 0, float fixedHeight = 0.f,
               CardHeader header = CardHeader::Leading,
               const std::function<void()>& topSlot = {});
void CardEnd();

// The gap CardEnd appends after a card without a fixed height. Fixed cards append none.
[[nodiscard]] float CardGap();

// A card's inner padding, for callers spending what is left of a fixed height.
[[nodiscard]] float CardPad();

// Moves the card's description into a tooltip on its header tile, so the card starts at its
// first control. Painted at CardEnd, so it can be called from anywhere in the card.
// Falls back to MutedWrapped in place when there is no tile, including Centred headers.
// Returns whether the tile took it, so the caller only adds the paragraph's gap when it didn't.
// A second call appends a new paragraph.
bool CardAbout(const char* text);

// A `width`-wide column pinned to the right of the header band, vertically centred. It claims no
// layout. Returns false with no card or header, when the band is too narrow, or when the body is
// clipping, since the band is then outside the body's scissor. On false don't call CardHeaderEnd
// and draw the control in the body instead.
bool CardHeaderBegin(float width);
void CardHeaderEnd();

// A card's single action, as a button in the header band. Dimmed while `blocked`, but still
// returns true on press so the caller can say why. Call it from CardBegin's header slot.
// Falls back to a full-width body button when the band can't hold it, so the control is never lost.
bool CardAction(const char* label, IconRef icon, bool blocked, const char* tooltip,
                ButtonStyle style = ButtonStyle::Ghost);

// Several header actions as one group, drawn left to right. Two CardAction calls would stack on
// top of each other because each pins itself to the right.
// Returns the pressed index or -1, blocked ones included. A labelled group that doesn't fit is
// retried as icon buttons before falling back to stacked body buttons.
// `compact` always draws that action as a square icon button in the band, with the tooltip
// carrying the meaning. The body fallback is always labelled.
struct CardActionDef {
    const char* label;
    IconRef icon;
    bool blocked = false;
    const char* tooltip = nullptr;
    ButtonStyle style = ButtonStyle::Ghost;
    bool compact = false;
};

int CardActions(const CardActionDef* actions, int count);

// A card's single selector in the header band. The field shows the current choice, so the label
// moves into its tooltip. `tooltip` replaces the label on hover when the picker needs a sentence.
// Falls back to a full Dropdown row in the body. Call it from CardBegin's header slot.
bool CardPicker(const char* label, int* value, const std::vector<std::string>& names,
                const char* tooltip = nullptr, float width = 0.f);

// A card's single on/off filter in the header band, drawn as a list-row switch with its label.
// It toggles `*value` itself and returns true on the frame it changed.
// Same fallback order as CardActions. Labelled switch, then the bare switch with the label as its
// tooltip, then a full Toggle row in the body. `description` is the hover text in the band and the
// second line in the body. Call it from CardBegin's header slot.
bool CardToggle(const char* label, bool* value, const char* description = nullptr);

// What the last card would have measured on its own, for callers that pin card heights.
// CardOverflow is the height the pin denied, so add it. CardStretch is the height the card took
// only because the pin offered it, so subtract it. It is signed, and clamping it at zero would
// cache a shrunken card as its natural size. Both are 0 for a card without a pinned height.
// Single slot. Reset before drawing one card and read right after.
void CardMeasureReset();
[[nodiscard]] float CardOverflow();
[[nodiscard]] float CardStretch();

// How much of the last card's natural height could still be given up to meet a shorter pin.
// Hand it back next frame through CardPinHint.
[[nodiscard]] float CardAbsorb();

// The caller's measurement of the next card, consumed by the next CardBegin. A card's own memory
// is keyed by position, so it reads zero for a frame when the card moves. A grid slot doesn't move.
// `wasClipped` is last frame's CardDidClip and gives the clip decision hysteresis.
// `doubleBarred` is last frame's CardDidDoubleBar. It makes CardIsScrolling report true so a
// nested list hands its scrolling to the card and only one bar shows.
// `clipPeak` is last frame's CardClipPeak. A clipped card un-clips once its wanted height has come
// well down from that peak and fits again, so transient chrome can't keep it clipped.
void CardPinHint(float naturalHeight, float absorb, bool wasClipped = false,
                 bool doubleBarred = false, float clipPeak = 0.f);

// Whether any card since CardMeasureReset opened a scroll region for its body.
[[nodiscard]] bool CardDidClip();

// Whether any card since CardMeasureReset showed its own scrollbar and a nested one together.
[[nodiscard]] bool CardDidDoubleBar();

// The tallest any card since CardMeasureReset measured while clipped, or 0.
[[nodiscard]] float CardClipPeak();

// Declares that `extra` of the height just laid out in the current card came from the card's box
// rather than the content. Negative means rows were given up to fit. `absorb` is how much more of
// the natural height could still be given back. While absorb is left the card won't clip, which
// would only put a second scrollbar over the list's own.
void CardFilled(float extra, float absorb = 0.f);

// Whether the current card clipped its body this frame, or was double-barred last frame.
// Anything sizing itself to the room left in the pin should check this. Inside a clipped body the
// cursor moves with the scroll, so that room looks like it grows.
[[nodiscard]] bool CardIsScrolling();

// Height for an empty-state notice. A notice that turns out to be the last thing in its card
// grows to fill the card's spare room a frame later, so notices in neighbouring cards line up.
// `base` is the minimum. Call NoteNoticeDrawn right after drawing at the returned height.
[[nodiscard]] float CardNoticeHeight(float base);
void NoteNoticeDrawn(float used, float base);

// Records a trailing gap a widget claims but doesn't paint, so the card's bottom pad is measured
// from the last thing drawn. Otherwise a pinned card would scroll to reveal empty glass.
// Call it right after ItemSize. A gap with anything after it is ignored.
void NoteTrailingGap(float gap);

// An id from the string alone, with no window in it. For layout state, since a pinned card moves
// its body into a scroll child when it starts clipping and per-window state would be lost.
// The string must be unique across the menu.
[[nodiscard]] ImGuiID StableId(std::string_view s);

// A block that animates open and shut. Returns false while fully closed, and then DisclosureEnd
// must not be called. `id` names the child window, `stableKey` keys the remembered height and the
// ramp so they survive a window change. The height is last frame's content height times an eased
// 0..1, so a block that was never open measures itself while it is still a sliver.
bool DisclosureBegin(const char* id, bool open, ImGuiID stableKey);
void DisclosureEnd();

// Modal dialog. A centred glass card over a dimmed screen with a tile, title, body and a
// Cancel/Confirm pair. ImGui's popup handles focus trapping, the dim, Escape and click-out.
// ConfirmModal and PromptModal are drawn every frame and do nothing until ModalOpen names them.
// Use ModalBegin/ModalEnd directly for anything else.
enum class ModalResult {
    None,      // still open, or not open at all
    Confirm,
    Cancel,
};

// Opens the modal with this id. Call it from the same ImGui id stack that draws it, usually the
// same card, since that is where ImGui records the open popup.
void ModalOpen(const char* id);

// Whether it is on screen.
[[nodiscard]] bool ModalIsOpen(const char* id);

// Returns false when the modal isn't open, and then ModalEnd must not be called.
// `width` of 0 takes the default dialog width.
bool ModalBegin(const char* id, const char* title, IconRef icon = {}, Tile tone = Tile::Blue,
                float width = 0.f);
void ModalEnd();
// A dialog headed by the mod's own mark and title, with `lead` over it, like "Welcome to". For the kit's own
// dialogs about the mod itself.
bool ModalBeginBranded(const char* id, const char* lead, float width = 0.f);

// The Cancel/Confirm pair, and the only thing that closes the dialog from inside. `blocked` dims
// Confirm and swallows its press.
ModalResult ModalFooter(const char* confirmLabel, bool danger = false, bool blocked = false);

// A yes/no question.
ModalResult ConfirmModal(const char* id, const char* title, const char* body,
                         const char* confirmLabel, bool danger = false, IconRef icon = {});

// A question with one text field. `value` is edited in place and isn't cleared on cancel, so seed
// it before opening. The field takes focus and Enter confirms.
// Confirm is blocked while the field is empty unless `allowEmpty`, for when clearing is a real answer.
ModalResult PromptModal(const char* id, const char* title, const char* body, std::string* value,
                        const char* placeholder, const char* confirmLabel, bool danger = false,
                        IconRef icon = {}, bool allowEmpty = false);

// A group heading inside a page. Small tile, bold title, optional count chip and a description.
void SectionHeading(IconRef icon, const char* title, const char* description = nullptr,
                    int count = -1, Tile tone = Tile::Blue);

// Text tabs with an underline that slides to the selection. Returns true when it changed.
// It never runs past the width it is given. It drops padding first and then scrolls. Past six tabs
// it always scrolls, with hover chevrons at each end, so the count that fits doesn't change with
// the window or scale.
// `tips` is optional and parallel to `names`. A null or empty entry means no tooltip.
bool TabStrip(const char* id, int* active, const char* const* names, int count,
              const char* const* tips = nullptr);

// The width TabStrip needs. Natural width up to six tabs, then the widest six plus both chevrons.
// Ask this before splitting a row between the strip and something else.
[[nodiscard]] float TabStripWidth(const char* const* names, int count);

// The nav rail down the left of the shell. Each entry is a glyph with its name under it.
// `tones` may be null, which means the user's accent. Only pass tones for entries that should
// deliberately differ from it. `badges` may be null. A non-zero entry draws an unread pip.
// When entries don't fit it scrolls, with chevrons that show only while hovered.
// Returns true when the selection changed.
bool NavRail(const char* id, int* active, const IconRef* icons, const char* const* names,
             const Tile* tones, const int* badges, int count, float height);

// The rail's authored width, which the shell needs to lay out beside it.
[[nodiscard]] float NavRailWidth();

// A selectable row for lists. `actions` reserves room at the right edge for that many buttons,
// drawn with ListRowAction right after. The row keeps its own click.
bool ListRow(const char* label, bool selected, const char* rightText = nullptr,
             IconRef icon = {}, int actions = 0);

// A trailing button drawn into the row that just reserved it. Call it straight after its ListRow.
// `index` 0 is the leftmost. Returns true on press even while `blocked`, and dims when blocked.
// The row defers its hover through AllowOverlap, so its own hover is one frame late.
bool ListRowAction(int index, const char* id, IconRef icon, const char* tooltip = nullptr,
                   bool blocked = false);

// A trailing slot as a switch, for a row whose trailing control is a state. An icon can't show
// which of two modes is on. Same rules as ListRowAction. Flips `value` and returns true on change.
bool ListRowSwitch(int index, const char* id, bool* value, const char* tooltip = nullptr);

// The centre and side of the square reserved at `index`, for the caller to paint into, like a
// colour swatch. Reserves and hits nothing. Same rules as ListRowAction.
// The centre is (0,0) when there is no row.
[[nodiscard]] ImVec2 ListRowActionCentre(int index);
[[nodiscard]] float ListRowActionSide();

// A coloured Badge in the row's trailing text slot, for a state that needs a colour. Pass
// `rightText` as null on that row. Same rules as ListRowAction.
void ListRowBadge(const char* text, ImU32 color, IconRef icon = {});

// A section heading inside a list that takes exactly one row's pitch, so ImGuiListClipper and
// BrowserListHeight can count it as one item. The text sits at the centre of the whole gap
// between the rows around it. Draw it like a ListRow, inside the list child at zero ItemSpacing.
void ListSectionRow(const char* text);

// A ListRow's height plus the gap to the next. ImGuiListClipper needs this before any row exists,
// and a wrong value makes the last rows unreachable or the list jitter.
[[nodiscard]] float ListRowHeight();

// A label and a right-aligned muted value on one line.
void KeyValue(const char* key, const char* value, ImU32 valueColor = 0);

// Values to read, one under the other on a shared plate with a hairline between them. `help` goes
// under the name when it fits, and a line that had to cut something shows it whole in a tooltip.
// With `pictures` every line keeps room for its icon.
struct ReadoutLine {
    const char* name = "";
    const char* value = "";
    const char* help = nullptr;
    IconRef icon = {};
};
void ReadoutPlate(const ReadoutLine* lines, int count, bool pictures = false);

// The height of a KeyValue row, for sizing something placed beside it.
[[nodiscard]] float KeyValueHeight();

// Limits the flow layout to a fixed-width column from the cursor until PopColumnWidth.
// Both WorkRect and ContentRegionRect are clamped, since GetContentRegionAvail reads the latter
// outside tables. Restored LIFO in the same window.
void PushColumnWidth(float width);
void PopColumnWidth();

// Drops any Begin/End state still on the stacks. A fault caught inside a feature's OnRender skips
// the matching End calls, and a leftover entry would break every later frame. Each returns how
// many entries it dropped. Only ResetFrameStacks in shell.cpp should call these.
namespace detail {
int ResetContainerStacks();   // cards, disclosures, column clamps
int ResetModalStack();
int ResetDisplayDepth();
}  // namespace detail

// A tool card with a tile, a title with an optional tag, a wrapped description and one button
// pinned to the bottom so a row of cards lines up. Returns true when the button is pressed.
// `width` of 0 fills the content region. `disabled` greys it and swallows the press.
bool ActionCard(const char* id, IconRef icon, const char* title, const char* description,
                const char* buttonLabel, Tile tone = Tile::Blue, const char* tag = nullptr,
                bool disabled = false, bool danger = false, float width = 0.f);

// Indicators

// A soft outlined chip for standing facts, with the icon in the hue's text tint.
void Pill(const char* text, IconRef icon = {}, Tile tone = Tile::Blue);

// A status chip in an explicit semantic colour like ok, warn or danger.
void Badge(const char* text, ImU32 color, IconRef icon = {});

// The size Pill and Badge take, for placing one before it is drawn, like a chip in a header band.
[[nodiscard]] ImVec2 ChipSize(const char* text, bool hasIcon = false);

// An on/off readout. A glowing LED, a letterspaced label and the state word.
// `width` <= 0 sizes to the content with a minimum, so a row of them lines up.
void StatusChip(const char* label, const char* value, bool ok, float width = 0.f);

// The small uppercase tag beside a card title.
void Tag(const char* text);

// A number with a caption, sized to read at a glance.
void StatTile(const char* caption, const char* value, IconRef icon, ImU32 accent, float width);

void ProgressBar(float t01, float height = 0.f);
// The game's loading spinner art, rotated here since it doesn't animate itself. Falls back to a
// drawn arc while the atlas loads or when the game files can't be found.
void Spinner(float radius = 0.f);

// The same, positioned by its centre, for widgets doing their own layout.
void DrawSpinner(ImDrawList* dl, ImVec2 centre, float radius);
// In `colour` and not the accent, for a spinner on an accent ground.
void DrawSpinner(ImDrawList* dl, ImVec2 centre, float radius, ImU32 colour);

// What a panel shows when it has nothing to show, so an empty region reads as a state.
void EmptyState(IconRef icon, const char* title, const char* body = nullptr);
// The same with a button under the words, for the one thing that gets out of the state. True
// when it's pressed.
bool EmptyState(IconRef icon, const char* title, const char* body, const char* action);

// Scrolling

// A slim scrollbar for a child with NoScrollbar set. Call it inside the child, last. The pill
// drags, the track pages and the end chevrons step, all repeating while held. It also takes the
// wheel and eases the scroll, which is why every scroll region should call it.
// Reserve the full gutter for it, not just the visible pill.
// `outset` moves the track that many pixels right into the card's padding. Only pass it when that
// gutter is really empty.
void OverlayScrollbar(float outset = 0.f);

// Fades the bottom edge of the current scrolling child and what scrolls inside it while there's more
// below. Call it last, before OverlayScrollbar, which mustn't fade.
void ScrollFade();

// The small extra extent OverlayScrollbar adds past the last item so its bottom hairline isn't
// scissored. Content sized to exactly one viewport must take this off its height.
[[nodiscard]] float ScrollTail();

// A paged form of OverlayScrollbar with one dot per stop instead of a pill. `stops` are content
// offsets from GetCursorPosY at each stop's top. Nothing is drawn for fewer than two stops.
// Call it where OverlayScrollbar would go and never both, or the wheel moves twice. Stops should
// be no taller than the viewport. `outset` works as in OverlayScrollbar.
void SnapDots(const float* stops, int count, float outset = 0.f);

// Shared drawing primitives

// Concentric rounded rects with falling alpha in the shade colour.
void DropShadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float strength);

// The glass card surface on its own with no layout, for anything that owns its own rect.
void GlassRect(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float strength = 1.f,
               ImU32 border = 0);

// Which wall of the container an accent edge runs down.
enum class EdgeSide { Left, Right };

// The selection bar down one wall of a rounded container. `min`, `max` and `rounding` describe the
// container. The bar's inner edge follows the corner arc, which a rounded thin rect can't do since
// ImGui clamps its radius. Pass the box inside the container's hairline if it has one.
// `coverage` is the fraction of the height spanned, centred. 1 tapers into both corners. Less
// stays a pill inside the straight run.
void AccentEdge(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, ImU32 col,
                float thickness, float coverage = 1.f, EdgeSide side = EdgeSide::Left);

// Repaints every vertex added to `dl` since `firstVertex` with a linear gradient from `a` at
// `from` to `b` at `to`. Each vertex keeps its alpha so the anti-aliased fringe stays soft.
void GradientPaint(ImDrawList* dl, int firstVertex, ImVec2 from, ImVec2 to, ImU32 a, ImU32 b);

// Lets every vertex added to `dl` since `firstVertex` fade out, from whole at `from` to gone at `to`. For an edge something
// scrolls past, where painting over it would need the ground's own colour.
void FadeOut(ImDrawList* dl, int firstVertex, ImVec2 from, ImVec2 to);

// Fades all of `dl` out down the screen, from whole at `from` to gone at `to`. Anything that crosses
// either is split there first, so a tall card doesn't fade over its whole height.
void FadeBelow(ImDrawList* dl, float from, float to);

// Scales the alpha of every vertex added to the current window's draw list since DimBegin.
// ImGuiStyleVar_Alpha does nothing here since these widgets draw explicit colours.
// Tooltips and popups are on other draw lists and aren't affected.
[[nodiscard]] int DimBegin();
void DimEnd(int firstVertex, float alpha);

// The keyboard focus ring around a rect, in the accent unless `colour` is given.
// `unit` is two pixels at the caller's own scale, since the controller layout sizes from the
// screen and the keyboard and mouse layout from the theme.
void FocusRing(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius, float unit, ImU32 colour = 0);

// The DimEnd sweep over a whole window tree by root title, children included. Popups, modals and
// tooltips are their own roots and aren't touched. This is the menu opacity.
// Call it after the tree is closed and before anything outside it is drawn, or a toast drawn
// first would fade too.
void FadeWindowTree(const char* rootName, float alpha);

// A vertical two-stop gradient in a rounded rect. ImGui's AddRectFilledMultiColor can't round
// its corners.
void GradientRect(ImDrawList* dl, ImVec2 min, ImVec2 max, ImU32 top, ImU32 bottom,
                  float rounding, ImDrawFlags corners = ImDrawFlags_RoundCornersAll);

// One gradient stop. `at` is its position along the ramp, 0..1.
struct ColorStop {
    float at;
    ImU32 col;
};

// An elliptical radial gradient in a rounded rect. `centre` and `radii` are fractions of the rect,
// so the centre can sit outside it. The shape is tessellated here because a rounded-rect fill has
// no interior vertices to colour.
void RadialGradientRect(ImDrawList* dl, ImVec2 min, ImVec2 max, ImVec2 centre, ImVec2 radii,
                        const ColorStop* stops, int stopCount, float rounding);

// There is no Glow primitive on purpose. Stacked rounded rects read as a banded halo at large
// radii. Surfaces separate by gradient, hairline and DropShadow instead.

// Text weight at the draw call. A weight the loaded family lacks is synthesised.
enum class TextWeight { Regular = 0, Medium, Semibold };

// Which family the next text is set in. Display is for headings, Body for everything else.
// It is ambient state so MeasureText and DrawString always agree on the face. Prefer the
// DisplayFace guard over the raw push and pop.
enum class TextFace { Body = 0, Display };

void PushTextFace(TextFace face);
void PopTextFace();

struct DisplayFace {
    DisplayFace() { PushTextFace(TextFace::Display); }
    ~DisplayFace() { PopTextFace(); }
    DisplayFace(const DisplayFace&) = delete;
    DisplayFace& operator=(const DisplayFace&) = delete;
};

// Draws text at a type-scale size in the loaded UI font. Not called DrawText because
// <Windows.h> defines that as a macro.
void DrawString(ImDrawList* dl, float size, ImVec2 pos, ImU32 col, const char* text,
                const char* end = nullptr, TextWeight weight = TextWeight::Regular);

// Measures at a weight, since each weight of a real family has different advances.
[[nodiscard]] ImVec2 MeasureText(float size, const char* text, const char* end = nullptr,
                                 TextWeight weight = TextWeight::Regular);

// The `pos.y` for DrawString that optically centres `size` text on `cy`, from the font's baked
// glyph box. Use it whenever text lines up with something that isn't text. Halving the measured
// height or the size both land off centre.
// `reference` is the glyph whose ink gets centred. Leave it at "H" for words. Pass the text itself
// only when it is a single mark like an emoji.
[[nodiscard]] float TextTopForCentre(float size, float cy,
                                     TextWeight weight = TextWeight::Regular,
                                     const char* reference = "H");

// The ink height of the first glyph of `utf8` at `size`, or 0 when no loaded font has it.
// To size a mark to a wanted height use `size * wanted / GlyphInkHeight(size, mark)`.
[[nodiscard]] float GlyphInkHeight(float size, const char* utf8,
                                   TextWeight weight = TextWeight::Regular);

// Draws text and ellipsises the tail if it won't fit in `maxWidth`. Returns the width used.
// A clip rect would cut glyphs mid-stroke.
float DrawStringClipped(ImDrawList* dl, float size, ImVec2 pos, ImU32 col, const char* text,
                        float maxWidth, TextWeight weight = TextWeight::Regular);

// Draws letterspaced text at `pos` and returns the width used. Overline and Tag use it. Without
// `upper` it keeps its own case.
float DrawTracked(ImDrawList* dl, float size, ImVec2 pos, ImU32 col, const char* text,
                  float tracking = 0.10f, bool upper = true);

[[nodiscard]] float MeasureTracked(float size, const char* text, float tracking = 0.10f, bool upper = true);

// The height a wrapped run will take, without drawing it. `lineFactor` must match whatever draws
// it. 0 is the font's own advance as WrappedText uses by default.
[[nodiscard]] float WrappedTextHeight(const char* text, float size, float width,
                                      float lineFactor = 0.f,
                                      TextWeight weight = TextWeight::Regular);

// Left-ranged wrapped text at a position. `lineFactor` of 0 uses the font's line advance. Pass the
// same factor the block was measured with, or the box comes out a line short.
void WrappedText(ImDrawList* dl, const char* text, float size, ImVec2 pos, float width, ImU32 col,
                 TextWeight weight = TextWeight::Regular, float lineFactor = 0.f);

// Wrapped text with each line centred. ImGui only wraps left-ranged, so this places one line at a
// time. `lineFactor` is the line height as a multiple of the size.
void WrappedTextCentred(ImDrawList* dl, const char* text, float size, ImVec2 pos, float width,
                        ImU32 col, float lineFactor = 1.5f,
                        TextWeight weight = TextWeight::Regular);

// Converts a type-scale size to the pixel size ImGui wants, for PushFont or a raw AddText.
// ImGui sizes by the ascent-descent box and the type scale is the em square, so a raw size draws
// about a quarter too small.
[[nodiscard]] float FontPixels(float size);

// Where a label's visible text stops. Everything from "##" on is only for the ImGui id.
[[nodiscard]] const char* LabelEnd(const char* label);

// The visible part of a label, translated. Always take the id from the raw label and the drawn
// text from this, so switching language never changes an id.
[[nodiscard]] std::string TrLabel(const char* label);

// Tooltip in the kit's own chrome. `wrapWidth` of 0 is the default narrow column. Pass a wider
// one for a paragraph, like a CardAbout description.
void Tooltip(const char* text, float wrapWidth = 0.f);

// The same tooltip under a rect instead of at the pointer, for what the keyboard ring is on.
void TooltipAt(const char* text, ImVec2 min, ImVec2 max, float wrapWidth = 0.f);

}  // namespace xt::novus
