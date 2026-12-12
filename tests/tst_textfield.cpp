#define NIBBLER_TEST_SUITE "TestTextField"
#include "NibblerTest.h"

#include "core/MainThread.h"
#include "ui/Application.h"
#include "ui/Font.h"
#include "ui/Painter.h"
#include "widgets/PushButton.h"
#include "widgets/TextField.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <memory>
#include <string>
#include <vector>

// The text box: ImGui's text input laid into a widget of the toolkit's.
// The tests build ImGui frames of their own -- a context of their own that
// shares the application's fonts, a window over the whole of it as the
// application's window makes one -- and feed it the pointer and the keys,
// so the box is typed in as it would be on the screen, without a window
// on the desktop. What the box says comes out after each frame, from the
// main thread's queue, as it does in the application.

using namespace nibbler;

namespace {

std::unique_ptr<Application> application;
ImGuiContext* applicationContext = nullptr;
ImGuiContext* testContext = nullptr;

constexpr float kWidth = 800.0f;
constexpr float kHeight = 600.0f;

// The root of the boxes, a window as far as they can tell.
class TestRoot : public Widget
{
public:
    TestRoot()
    {
        setIsWindow(true);
        resize(static_cast<int>(kWidth), static_cast<int>(kHeight));
    }
};

// One frame, as Window::frame() builds it: the root painted into a window
// over the whole display; then what the frame posted, delivered.
void frame(Widget& root, bool deliver = true)
{
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(kWidth, kHeight);
    io.DeltaTime = 1.0f / 60.0f;
    // The atlas is the application's context's, which runs no frames
    // here: its frame is this context's to start, as ImGui asks of an
    // atlas a context does not own.
    ImFontAtlasUpdateNewFrame(io.Fonts, GImGui->FrameCount + 1, true);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(kWidth, kHeight));
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar
        | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground
        | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav
        | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
    ImGui::Begin("test", nullptr, flags);
    ImGui::PopStyleVar(4);
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->PushClipRect(ImVec2(0, 0), ImVec2(kWidth, kHeight), false);
    {
        Painter painter(list, PointF(0, 0), RectF(0, 0, kWidth, kHeight));
        root.render(painter);
    }
    list->PopClipRect();
    ImGui::End();
    ImGui::EndFrame();
    if (deliver)
        MainThread::drain();
}

void frames(Widget& root, int count)
{
    for (int i = 0; i < count; ++i)
        frame(root);
}

// The pointer to `at` (root coordinates, which are the display's), then a
// left click there: the press to the widget under it, as the window
// delivers one, and the button to ImGui, a frame each.
void click(Widget& root, Widget* target, const Point& at)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(static_cast<float>(at.x), static_cast<float>(at.y));
    frame(root);
    MouseEvent e;
    e.pos = at - target->mapTo(&root, Point(0, 0));
    e.button = MouseButton::Left;
    e.buttons = static_cast<int>(MouseButton::Left);
    target->dispatchMousePress(e);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame(root);
    e.buttons = 0;
    target->dispatchMouseRelease(e);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame(root);
    // Past the double-click time, so the next click is one of its own.
    frames(root, 24);
}

void type(Widget& root, const char* text)
{
    ImGui::GetIO().AddInputCharactersUTF8(text);
    frames(root, 3);
}

void key(Widget& root, ImGuiKey which, bool shift = false)
{
    ImGuiIO& io = ImGui::GetIO();
    if (shift) {
        io.AddKeyEvent(ImGuiMod_Shift, true);
        io.AddKeyEvent(ImGuiKey_LeftShift, true);
        frame(root);
    }
    io.AddKeyEvent(which, true);
    frame(root);
    io.AddKeyEvent(which, false);
    frame(root);
    if (shift) {
        io.AddKeyEvent(ImGuiMod_Shift, false);
        io.AddKeyEvent(ImGuiKey_LeftShift, false);
        frame(root);
    }
    frames(root, 2);
}

// What a box said, in order.
struct Heard {
    std::vector<std::string> edits;
    std::vector<bool> focus;
    int finished = 0;
};

void listen(TextField* field, Heard& heard)
{
    field->textEdited.connect([&heard](const std::string& text) { heard.edits.push_back(text); });
    field->focusChanged.connect([&heard](bool in) { heard.focus.push_back(in); });
    field->editingFinished.connect([&heard] { ++heard.finished; });
}

// The text input that has the keyboard, as ImGui holds it.
ImGuiInputTextState* activeInput()
{
    return GImGui->ActiveId != 0 ? ImGui::GetInputTextState(GImGui->ActiveId) : nullptr;
}

TextField* boxAt(TestRoot& root, int y)
{
    auto* field = new TextField(&root);
    field->setGeometry(Rect(20, y, 200, 32));
    return field;
}

// The middle of the empty part of a box: the caret goes to the end there.
Point pastTheText(const TextField* field)
{
    return Point(field->geometry().x + 180, field->geometry().y + 16);
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    application = std::make_unique<Application>("Nibbler test", Size(800, 600));
    applicationContext = ImGui::GetCurrentContext();
    NIBBLER_VERIFY(FontManager::instance().imFont(Font::Weight::Normal) != nullptr);
    // A context of the tests' own, on the application's fonts: frames
    // built in it need no platform window and no renderer.
    testContext = ImGui::CreateContext(ImGui::GetIO().Fonts);
    ImGui::SetCurrentContext(testContext);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.ConfigInputTrickleEventQueue = true;
    io.AddFocusEvent(true);
}

NIBBLER_CLEANUP_TEST_CASE()
{
    ImGui::DestroyContext(testContext);
    ImGui::SetCurrentContext(applicationContext);
    application.reset();
}

NIBBLER_TEST_CASE(aClickGivesItTheKeyboard_andTypingEditsTheText)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    field->setPlaceholder("8085");
    Heard heard;
    listen(field, heard);
    frames(root, 2);
    NIBBLER_VERIFY(!field->hasFocus());
    // The placeholder is no text.
    NIBBLER_COMPARE(field->text(), std::string());

    click(root, field, pastTheText(field));
    NIBBLER_VERIFY(field->hasFocus());
    NIBBLER_COMPARE(heard.focus, (std::vector<bool> { true }));
    NIBBLER_VERIFY(activeInput() != nullptr);
    NIBBLER_VERIFY(!(activeInput()->Flags & ImGuiInputTextFlags_Password));

    type(root, "8086");
    NIBBLER_COMPARE(field->text(), std::string("8086"));
    NIBBLER_VERIFY(!heard.edits.empty());
    NIBBLER_COMPARE(heard.edits.back(), std::string("8086"));
    NIBBLER_COMPARE(heard.finished, 0);

    // Backspace takes the character before the caret.
    key(root, ImGuiKey_Backspace);
    NIBBLER_COMPARE(field->text(), std::string("808"));
    NIBBLER_COMPARE(heard.edits.back(), std::string("808"));

    // Enter: done, the text as it is.
    key(root, ImGuiKey_Enter);
    NIBBLER_VERIFY(!field->hasFocus());
    NIBBLER_COMPARE(field->text(), std::string("808"));
    NIBBLER_COMPARE(heard.focus, (std::vector<bool> { true, false }));
    NIBBLER_COMPARE(heard.finished, 1);

    // Typing now goes nowhere.
    type(root, "1");
    NIBBLER_COMPARE(field->text(), std::string("808"));
}

NIBBLER_TEST_CASE(whatItSaysComesAfterTheFrame)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    Heard heard;
    listen(field, heard);
    frames(root, 2);
    click(root, field, pastTheText(field));
    NIBBLER_VERIFY(field->hasFocus());

    // Typed in a frame, the text is the box's at once; the page hears of
    // it from the queue, never from inside the paint.
    ImGui::GetIO().AddInputCharactersUTF8("7");
    const size_t before = heard.edits.size();
    frame(root, false);
    frame(root, false);
    NIBBLER_COMPARE(field->text(), std::string("7"));
    NIBBLER_COMPARE(heard.edits.size(), before);
    MainThread::drain();
    NIBBLER_COMPARE(heard.edits.back(), std::string("7"));

    // setText() says nothing.
    field->clearFocus();
    MainThread::drain();
    const size_t edits = heard.edits.size();
    field->setText("9000");
    frames(root, 2);
    NIBBLER_COMPARE(field->text(), std::string("9000"));
    NIBBLER_COMPARE(heard.edits.size(), edits);
}

NIBBLER_TEST_CASE(escapePutsTheTextBack)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    field->setText("8085");
    Heard heard;
    listen(field, heard);
    frames(root, 2);

    // Given the keyboard by the page: the text selected, so typing
    // replaces it.
    field->setFocus();
    frames(root, 3);
    NIBBLER_VERIFY(field->hasFocus());
    NIBBLER_VERIFY(activeInput() != nullptr && activeInput()->HasSelection());
    type(root, "1");
    NIBBLER_COMPARE(field->text(), std::string("1"));

    key(root, ImGuiKey_Escape);
    NIBBLER_VERIFY(!field->hasFocus());
    NIBBLER_COMPARE(field->text(), std::string("8085"));
    NIBBLER_COMPARE(heard.edits.back(), std::string("8085"));
    NIBBLER_COMPARE(heard.finished, 1);
}

NIBBLER_TEST_CASE(aClickElsewhereTakesTheKeyboardAway)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    Heard heard;
    listen(field, heard);
    frames(root, 2);
    click(root, field, pastTheText(field));
    NIBBLER_VERIFY(field->hasFocus());
    click(root, &root, Point(600, 400));
    NIBBLER_VERIFY(!field->hasFocus());
    NIBBLER_COMPARE(heard.finished, 1);
    NIBBLER_COMPARE(heard.focus, (std::vector<bool> { true, false }));

    // A click on another box hands the keyboard to it.
    TextField* other = boxAt(root, 80);
    frames(root, 2);
    click(root, field, pastTheText(field));
    NIBBLER_VERIFY(field->hasFocus());
    click(root, other, pastTheText(other));
    NIBBLER_VERIFY(other->hasFocus());
    NIBBLER_VERIFY(!field->hasFocus());
    type(root, "x");
    NIBBLER_COMPARE(other->text(), std::string("x"));
    NIBBLER_COMPARE(field->text(), std::string());
}

NIBBLER_TEST_CASE(tabGoesToTheNextBoxOnThePage)
{
    TestRoot root;
    TextField* first = boxAt(root, 20);
    TextField* second = boxAt(root, 80);
    TextField* skipped = boxAt(root, 140);
    TextField* third = boxAt(root, 200);
    skipped->setEnabled(false);
    second->setText("second");
    frames(root, 2);

    click(root, first, pastTheText(first));
    NIBBLER_VERIFY(first->hasFocus());
    key(root, ImGuiKey_Tab);
    NIBBLER_VERIFY(!first->hasFocus());
    NIBBLER_VERIFY(second->hasFocus());
    // Its text selected, as Windows selects it.
    NIBBLER_VERIFY(activeInput() != nullptr && activeInput()->HasSelection());
    // Past the disabled one.
    key(root, ImGuiKey_Tab);
    NIBBLER_VERIFY(third->hasFocus());
    NIBBLER_VERIFY(!skipped->hasFocus());
    // Round from the last to the first, and back with Shift.
    key(root, ImGuiKey_Tab);
    NIBBLER_VERIFY(first->hasFocus());
    key(root, ImGuiKey_Tab, true);
    NIBBLER_VERIFY(third->hasFocus());
    // A box hidden is not gone to.
    second->hide();
    key(root, ImGuiKey_Tab, true);
    NIBBLER_VERIFY(first->hasFocus());
    // Tab is no text.
    NIBBLER_COMPARE(first->text(), std::string());
    NIBBLER_COMPARE(third->text(), std::string());
}

NIBBLER_TEST_CASE(aPasswordShowsStarsUntilTheEyeIsClicked)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    field->setPassword(true);
    NIBBLER_VERIFY(field->isPassword());
    PushButton* eye = field->revealButton();
    NIBBLER_VERIFY(eye != nullptr && eye->isVisible());
    // At the right end of the box.
    NIBBLER_COMPARE(eye->geometry(), Rect(200 - 30 - 4, 4, 30, 24));
    frames(root, 2);

    click(root, field, Point(40, 36));
    NIBBLER_VERIFY(field->hasFocus());
    NIBBLER_VERIFY(activeInput() != nullptr);
    NIBBLER_VERIFY(activeInput()->Flags & ImGuiInputTextFlags_Password);
    type(root, "secret");
    // Stars on the screen, the text itself to the page.
    NIBBLER_COMPARE(field->text(), std::string("secret"));

    // The eye shows it, and the keyboard stays in the box.
    const Point onTheEye = eye->mapTo(&root, Point(15, 12));
    click(root, eye, onTheEye);
    NIBBLER_VERIFY(field->isRevealed());
    NIBBLER_VERIFY(field->hasFocus());
    NIBBLER_VERIFY(activeInput() != nullptr);
    NIBBLER_VERIFY(!(activeInput()->Flags & ImGuiInputTextFlags_Password));
    // The caret where it was: typing goes on at the end.
    type(root, "2");
    NIBBLER_COMPARE(field->text(), std::string("secret2"));
    click(root, eye, onTheEye);
    NIBBLER_VERIFY(!field->isRevealed());
    NIBBLER_VERIFY(activeInput() != nullptr);
    NIBBLER_VERIFY(activeInput()->Flags & ImGuiInputTextFlags_Password);

    // A plain box again: no eye.
    field->setPassword(false);
    NIBBLER_VERIFY(!eye->isVisible());
}

NIBBLER_TEST_CASE(textSetWhileTypedInIsTakenUp)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    field->setText("8085");
    frames(root, 2);
    click(root, field, pastTheText(field));
    NIBBLER_VERIFY(field->hasFocus());
    // The page puts a value of its own in, as a reset does: the edit goes
    // on from it, the caret at its end.
    field->setText("9000");
    frames(root, 2);
    NIBBLER_VERIFY(field->hasFocus());
    type(root, "1");
    NIBBLER_COMPARE(field->text(), std::string("90001"));
}

NIBBLER_TEST_CASE(aBoxGoneTakesItsInputWithIt)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    frames(root, 2);
    click(root, field, pastTheText(field));
    type(root, "abc");
    NIBBLER_VERIFY(field->hasFocus());
    // Deleted while typed in, as a page that goes; a new box -- at the
    // same address, as often as not -- has neither the keyboard nor the
    // text.
    delete field;
    TextField* next = boxAt(root, 20);
    frames(root, 3);
    NIBBLER_VERIFY(!next->hasFocus());
    NIBBLER_COMPARE(next->text(), std::string());
    NIBBLER_VERIFY(GImGui->ActiveId == 0);
}

NIBBLER_TEST_CASE(itTakesNoMoreThanItsLength)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    NIBBLER_COMPARE(field->maxLength(), 256);
    field->setMaxLength(4);
    frames(root, 2);
    click(root, field, pastTheText(field));
    type(root, "123456");
    NIBBLER_COMPARE(field->text(), std::string("1234"));
    // Set, it is cut, not inside a character.
    field->clearFocus();
    field->setText("ab\xC3\xA4\xC3\xB6");
    NIBBLER_COMPARE(field->text(), std::string("ab\xC3\xA4"));
    field->setMaxLength(3);
    NIBBLER_COMPARE(field->text(), std::string("ab"));
}

NIBBLER_TEST_CASE(disabledOrHidden_itLetsGoOfTheKeyboard)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    Heard heard;
    listen(field, heard);
    frames(root, 2);
    click(root, field, pastTheText(field));
    NIBBLER_VERIFY(field->hasFocus());
    field->setEnabled(false);
    frames(root, 2);
    NIBBLER_VERIFY(!field->hasFocus());
    NIBBLER_COMPARE(heard.finished, 1);
    // Disabled, neither a click nor the page gives it the keyboard.
    click(root, field, pastTheText(field));
    NIBBLER_VERIFY(!field->hasFocus());
    field->setFocus();
    frames(root, 3);
    NIBBLER_VERIFY(!field->hasFocus());
    type(root, "1");
    NIBBLER_COMPARE(field->text(), std::string());

    field->setEnabled(true);
    field->setFocus();
    frames(root, 3);
    NIBBLER_VERIFY(field->hasFocus());
    field->hide();
    frames(root, 2);
    NIBBLER_VERIFY(!field->hasFocus());
    NIBBLER_COMPARE(heard.finished, 2);
}

NIBBLER_TEST_CASE(invalidIsAMarkOnly)
{
    TestRoot root;
    TextField* field = boxAt(root, 20);
    field->setText("70000");
    NIBBLER_VERIFY(!field->isInvalid());
    field->setInvalid(true);
    NIBBLER_VERIFY(field->isInvalid());
    frames(root, 2);
    // Still typed in as any box.
    click(root, field, pastTheText(field));
    NIBBLER_VERIFY(field->hasFocus());
    key(root, ImGuiKey_Backspace);
    NIBBLER_COMPARE(field->text(), std::string("7000"));
    NIBBLER_VERIFY(field->isInvalid());
    field->setInvalid(false);
    NIBBLER_VERIFY(!field->isInvalid());

    // One line, 32 px, 64 px at the least.
    NIBBLER_COMPARE(field->sizeHint(), Size(160, 32));
    NIBBLER_COMPARE(field->minimumSizeHint(), Size(64, 32));
}
