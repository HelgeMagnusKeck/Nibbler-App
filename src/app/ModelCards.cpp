#include "ModelCards.h"

#include "CardBuilder.h"
#include "DisplayText.h"
#include "MemoryPreview.h"
#include "ModelOptionsPage.h"
#include "PageKit.h"
#include "core/utils/Paths.h"
#include "platform/FolderDialog.h"
#include "platform/ShellOpen.h"
#include "ui/Layout.h"
#include "widgets/CheckBox.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"

#include <algorithm>

namespace nibbler {

namespace {

// The cards that are no model's.
constexpr const char* kEarlier = "earlier";
constexpr const char* kList = "list";
constexpr const char* kNone = "none";

void say(Label* line, const std::string& text, TextRole role = TextRole::Secondary)
{
    line->setTextRole(role);
    line->setText(text);
}

} // namespace

ModelCards::ModelCards(ServerController* controller, Window* owner, bool setup, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_owner(owner)
    , m_setup(setup)
{
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_controller->changed.connect(this, [this] { update(); });
    m_controller->pcChecked.connect(this, [this] { update(); });
    m_controller->plansChanged.connect(this, [this] { refresh(); });
    m_controller->modelsChanged.connect(this, [this] { refresh(); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    m_controller->statsUpdated.connect(this, [this](const ServerStats&) { refresh(); });
    m_controller->kernelInstallChanged.connect(this, [this] { refresh(); });
    m_controller->modelInstallProgress.connect(this, [this](const ModelInstallProgress&) { refresh(); });
    m_controller->modelInstallFinished.connect(this, [this](const ModelInstallResult& result) {
        m_lastRequest = m_controller->modelInstallRequest();
        const std::string& card = m_lastRequest.model.empty() ? m_lastRequest.kernel : m_lastRequest.model;
        m_differing = result.differing;
        if (result.ok || result.cancelled)
            m_errors.erase(card);
        else
            m_errors[card] = result.error;
        if (result.ok)
            m_offers.erase(m_lastRequest.kernel);
        update();
    });
    rebuild();
}

ModelCards::~ModelCards() = default;

std::vector<ModelPart> ModelCards::partsOf(const ModelCard& card) const
{
    return card.partsFor(m_controller->gpus());
}

// ---------------------------------------------------------------------
// What there is to show
// ---------------------------------------------------------------------

std::string ModelCards::outline() const
{
    std::string out = m_controller->earlierFound() ? "|earlier" : "";
    if (m_controller->takingOver())
        out += "|taking";
    for (const std::string& gpu : m_controller->gpus())
        out += "|gpu:" + gpu;
    for (const std::string& note : m_controller->earlierNotes())
        out += "|" + note;
    out += "|" + m_controller->earlierError();
    for (const ModelEntry& entry : m_controller->settings().models) {
        out += "|" + entry.name + "=" + entry.kernel + "=" + entry.dir;
        for (const auto& [key, value] : entry.options)
            out += "," + key + "=" + value;
    }
    for (const ModelCard& card : m_controller->cards())
        out += "|" + card.kernel + ":" + card.title;
    for (const Kernels::Installed& kernel : m_controller->installedKernels())
        out += "|" + kernel.name + ":" + kernel.version;
    for (const ModelCard* card : m_controller->offers())
        out += "|offer:" + card->kernel + ":" + m_controller->kernelUpdate(card->kernel);
    if (m_controller->kernelList().origin == KernelList::Origin::None)
        out += m_controller->kernelListReading() ? std::string("|reading") : "|list:" + m_controller->kernelListError();
    if (noneForThisPc())
        out += "|none";
    return out;
}

bool ModelCards::noneForThisPc() const
{
    return m_controller->installed().present && m_controller->pcFacts() && !m_controller->kernelsReading()
        && m_controller->kernelList().origin != KernelList::Origin::None && m_controller->settings().models.empty()
        && m_controller->cards().empty() && m_controller->offers().empty();
}

void ModelCards::update()
{
    m_files.clear();
    if (outline() == m_outline) {
        refresh();
        return;
    }
    // From the queue: a click on a button of the cards may have led here.
    if (std::exchange(m_rebuildPosted, true))
        return;
    postSelf([this] {
        m_rebuildPosted = false;
        rebuild();
    });
}

void ModelCards::rebuild()
{
    m_files.clear();
    m_outline = outline();
    for (const CardView& view : m_views)
        if (view.head)
            m_open[view.name] = static_cast<ExpanderHeader*>(view.head)->isOpen();
    m_views.clear();
    while (!children().empty())
        delete children().front();

    Widget* cards = PageKit::column(this, PageKit::kCardGap);
    layout()->addWidget(cards);
    const ServerSettings& settings = m_controller->settings();
    if (m_controller->earlierFound() || m_controller->takingOver() || !m_controller->earlierNotes().empty())
        buildEarlier(cards);
    for (const ModelEntry& entry : settings.models)
        buildModel(cards, entry);
    for (const ModelCard& card : m_controller->cards()) {
        const bool there = std::any_of(settings.models.begin(), settings.models.end(),
                                       [&](const ModelEntry& m) { return m.kernel == card.kernel; });
        if (!there)
            buildOffer(cards, card);
    }
    for (const ModelCard* card : m_controller->offers()) {
        const bool there = std::any_of(settings.models.begin(), settings.models.end(),
                                       [&](const ModelEntry& m) { return m.kernel == card->kernel; });
        if (!there)
            buildOffer(cards, *card);
    }
    if (m_controller->kernelList().origin == KernelList::Origin::None)
        buildList(cards);
    if (noneForThisPc())
        buildNone(cards);
    if (!m_remove.empty() && !view(m_remove))
        m_remove.clear();
    refresh();
    updateGeometry();
}

PushButton* ModelCards::button(CardView& view, Widget* parent, const std::string& key, const std::string& text,
                               std::function<void()> does)
{
    auto* made = new PushButton(text, PushButton::Kind::Standard, parent);
    if (parent && parent->layout())
        parent->layout()->addWidget(made);
    made->clicked.connect(this, std::move(does));
    view.buttons[key] = made;
    return made;
}

void ModelCards::buildEarlier(Widget* cards)
{
    CardView view;
    view.name = kEarlier;
    CardBuilder card(cards);
    if (m_controller->earlierFound() || m_controller->takingOver()) {
        PushButton* take = button(view, nullptr, "take", "Use them", [this] { m_controller->takeOverEarlier(); });
        take->setKind(PushButton::Kind::Accent);
        view.status = card.header("Models of an earlier Nibbler", { take }).status;
        view.rows["line"].line = card.detailRow("Models and settings", nullptr, true);
        const std::string& error = m_controller->earlierError();
        say(view.rows["line"].line,
            error.empty() ? "Taken over with their options. The model files are used where they are." : error,
            error.empty() ? TextRole::Secondary : TextRole::Critical);
    } else {
        card.header("Taken over from an earlier Nibbler");
        std::string notes;
        for (const std::string& note : m_controller->earlierNotes())
            notes += (notes.empty() ? "" : "\n") + note;
        view.rows["line"].line = card.detailRow("Left out", nullptr, true);
        say(view.rows["line"].line, notes);
    }
    view.card = card.finish();
    cards->layout()->addWidget(view.card);
    m_views.push_back(std::move(view));
}

void ModelCards::buildList(Widget* cards)
{
    const bool reading = m_controller->kernelListReading();
    if (!reading && m_controller->kernelListError().empty())
        return;
    CardView view;
    view.name = kList;
    CardBuilder card(cards);
    PushButton* again = button(view, nullptr, "again", "Try again", [this] { m_controller->refreshKernelList(true); });
    again->setVisible(!reading);
    view.status = card.header("More models", { again }).status;
    if (reading)
        view.status->setText("Looking for them");
    else
        say(view.status, "The list could not be read", TextRole::Caution);
    view.card = card.finish();
    cards->layout()->addWidget(view.card);
    m_views.push_back(std::move(view));
}

void ModelCards::buildNone(Widget* cards)
{
    std::string gpus;
    for (const GpuRow& gpu : m_controller->pcFacts()->gpus)
        gpus += (gpus.empty() ? "" : " or ") + gpu.name + (gpu.architecture.empty() ? "" : " (" + gpu.architecture + ")");
    CardView view;
    view.name = kNone;
    CardBuilder card(cards);
    card.header("No model for this PC yet");
    view.rows["line"].line = card.detailRow("GPU", nullptr, true);
    say(view.rows["line"].line, gpus.empty() ? "None from NVIDIA or AMD was found, and the models need one."
                                             : "None of this server's models runs on " + gpus + ".", TextRole::Caution);
    view.card = card.finish();
    cards->layout()->addWidget(view.card);
    m_views.push_back(std::move(view));
}

void ModelCards::addRow(CardBuilder& card, CardView& view, const std::string& key, const char* title, Widget* control)
{
    Row made;
    made.line = card.detailRow(title, control, true);
    made.part = static_cast<CardPart*>(made.line->parentWidget()->parentWidget());
    view.rows[key] = made;
}

void ModelCards::addJobRow(CardBuilder& card, CardView& view)
{
    Widget* buttons = PageKit::row(this, 8);
    button(view, buttons, "replace", "Replace the files", [this] { replaceFiles(); });
    button(view, buttons, "cancel", "Cancel", [this] { m_controller->cancelModelInstall(); });
    addRow(card, view, "job", "Files", buttons);
}

void ModelCards::addKernelRow(CardBuilder& card, CardView& view)
{
    Widget* buttons = PageKit::row(this, 8);
    button(view, buttons, "kernel", "Update", [this, kernel = view.kernel] { m_controller->installKernel(kernel); });
    button(view, buttons, "cancelKernel", "Cancel", [this] { m_controller->cancelKernelInstall(); });
    addRow(card, view, "kernel", "Kernel", buttons);
}

void ModelCards::addRemoveRows(CardBuilder& card, CardView& view)
{
    view.removeFiles = new CheckBox("Delete");
    view.removeFiles->toggled.connect(this, [this](bool on) { setRemoveFiles(on); });
    addRow(card, view, "removeFiles", "Its files too", view.removeFiles);
    // Cancel comes where Remove was: a second click by mistake removes
    // nothing.
    Widget* buttons = PageKit::row(this, 8);
    const std::string name = view.name;
    button(view, buttons, "removeNow", "Remove it", [this, name] { remove(name); })->setKind(PushButton::Kind::Accent);
    button(view, buttons, "keep", "Cancel", [this] {
        m_remove.clear();
        refresh();
    });
    button(view, buttons, "remove", "Remove", [this, name] {
        const CardView* its = this->view(name);
        if (!its)
            return;
        m_remove = name;
        m_removeFiles = false;
        const ModelInstaller::Status files = ModelInstaller::inspect(m_controller->ownFiles(removalOf(*its)), {});
        m_removeBytes = files.bytesPresent + files.bytesPartial;
        refresh();
    });
    addRow(card, view, "remove", "Remove", buttons);
}

void ModelCards::buildModel(Widget* cards, const ModelEntry& entry)
{
    const std::string name = entry.name;
    const ModelCard* its = m_controller->card(entry.kernel);
    CardView view;
    view.name = name;
    view.kernel = entry.kernel;
    CardBuilder card(cards);
    card.setCollapsible(true);
    std::vector<Widget*> actions;
    if (!m_setup) {
        actions = { button(view, nullptr, "options", "Options", [this, name] { optionsRequested.emit(name); }),
                    button(view, nullptr, "load", "Load", [this, name] {
                        const ServerModel* now = m_controller->model(name);
                        if (now && now->state == ServerModel::State::Loaded)
                            m_controller->unload(name);
                        else
                            m_controller->load(name);
                    }) };
    }
    const CardBuilder::Header head = card.header(m_controller->modelTitle(name).c_str(), actions);
    view.head = head.part;
    view.status = head.status;
    const auto row = [&](const std::string& key, const char* title, Widget* control) {
        addRow(card, view, key, title, control);
    };

    addJobRow(card, view);
    addKernelRow(card, view);
    if (!m_setup) {
        row("error", "Not loaded", nullptr);
        row("memory", "Memory", nullptr);
        row("default", "Default model", button(view, nullptr, "default", "Make default", [this, name] {
                ServerSettings settings = m_controller->settings();
                settings.defaultModel = name;
                std::string error;
                if (m_controller->saveSettings(std::move(settings), &error))
                    m_errors.erase(name);
                else
                    m_errors[name] = error;
                update();
            }));
    }
    PushButton* open = button(view, nullptr, "folder", "Open folder", [dir = entry.dir] { ShellOpen::openFolder(dir); });
    open->setIcon(":/nibbler/icons/folder.svg");
    row("folder", "Folder", open);
    if (its) {
        row("files", "Model files", button(view, nullptr, "check", "Check", [this, name] {
                if (const ModelEntry* now = m_controller->settings().model(name))
                    start(requestFor(*now));
            }));
        buildParts(card, view, entry, *its);
    }
    addRemoveRows(card, view);

    const auto open_ = m_open.find(name);
    static_cast<ExpanderHeader*>(view.head)->setOpen(open_ != m_open.end() ? open_->second : false);
    view.card = card.finish();
    cards->layout()->addWidget(view.card);
    m_views.push_back(std::move(view));
}

void ModelCards::buildParts(CardBuilder& card, CardView& view, const ModelEntry& entry, const ModelCard& its)
{
    // Those it does not use so far. One may take another's place.
    const std::vector<std::string> used = m_controller->partsInUse(entry);
    for (const ModelPart& part : partsOf(its)) {
        if (part.required || part.option.empty() || std::find(used.begin(), used.end(), part.name) != used.end())
            continue;
        const auto set = entry.options.find(part.option);
        const bool replaces = set != entry.options.end() && !set->second.empty();
        PushButton* get = button(view, nullptr, "part:" + part.name, "Download",
                                 [this, name = entry.name, wanted = part.name] {
                                     if (const ModelEntry* now = m_controller->settings().model(name)) {
                                         ServerController::ModelRequest request = requestFor(*now, wanted);
                                         start(std::move(request));
                                     }
                                 });
        get->setIcon(":/nibbler/icons/download.svg");
        addRow(card, view, "part:" + part.name, part.title.c_str(), get);
        say(view.rows["part:" + part.name].line,
            part.about + (part.about.empty() ? "" : " ") + DisplayText::bytes(part.bytes()) + "."
                + (replaces ? " It replaces the one in use." : ""));
    }
}

void ModelCards::buildOffer(Widget* cards, const ModelCard& its)
{
    const std::string kernel = its.kernel;
    Offer& offer = m_offers[kernel];
    if (!offer.touched) {
        offer.parts.clear();
        for (const ModelPart& part : partsOf(its))
            if (!part.required && part.recommended)
                offer.parts.insert(part.name);
    }

    CardView view;
    view.name = kernel;
    view.kernel = kernel;
    view.offer = true;
    CardBuilder card(cards);
    card.setCollapsible(true);
    PushButton* get = button(view, nullptr, "download", "Download", [this, kernel] { download(kernel); });
    const CardBuilder::Header head = card.header(its.title.c_str(), { get });
    view.head = head.part;
    view.status = head.status;
    const auto row = [&](const std::string& key, const char* title, Widget* control) {
        addRow(card, view, key, title, control);
    };
    addJobRow(card, view);
    addKernelRow(card, view);
    row("about", "About", nullptr);
    say(view.rows["about"].line, its.about);
    {
        Widget* buttons = PageKit::row(this, 8);
        button(view, buttons, "asis", "Use as it is", [this, kernel] { useAsItIs(kernel); });
        PushButton* choose = button(view, buttons, "choose", "Choose folder", [this, kernel] {
            if (const auto picked = FolderDialog::pick(m_owner, "Choose the model's folder", m_offers[kernel].folder))
                useFolder(kernel, *picked);
        });
        choose->setIcon(":/nibbler/icons/folder.svg");
        row("folder", "Folder", buttons);
    }
    for (const ModelPart& part : partsOf(its)) {
        if (part.required)
            continue;
        auto* box = new CheckBox(part.recommended ? "Recommended" : "Include");
        box->setChecked(offer.parts.contains(part.name));
        box->toggled.connect(this, [this, kernel, name = part.name](bool on) { choosePart(kernel, name, on); });
        say(card.detailRow(part.title.c_str(), box, true),
            part.about + (part.about.empty() ? "" : " ") + DisplayText::bytes(part.bytes()) + ".");
    }
    if (!its.license.name.empty()) {
        PushButton* licence = its.license.url.empty()
            ? nullptr
            : button(view, nullptr, "licence", "Open", [url = its.license.url] { ShellOpen::openUrl(url); });
        if (licence)
            licence->setIcon(":/nibbler/icons/open.svg");
        row("licence", "Model licence", licence);
        say(view.rows["licence"].line, its.license.name);
    }
    const bool installed = m_controller->installedKernel(kernel) != nullptr;
    if (installed && m_controller->kernelRemovable(kernel))
        addRemoveRows(card, view);
    const auto open = m_open.find(kernel);
    static_cast<ExpanderHeader*>(view.head)->setOpen(
        open != m_open.end() ? open->second : m_setup || installed || m_controller->settings().models.empty());
    view.card = card.finish();
    cards->layout()->addWidget(view.card);
    m_views.push_back(std::move(view));
}

// ---------------------------------------------------------------------
// How it stands
// ---------------------------------------------------------------------

void ModelCards::refresh()
{
    if (m_rebuildPosted)
        return;
    for (CardView& view : m_views) {
        if (view.name == kEarlier) {
            if (const auto take = view.buttons.find("take"); take != view.buttons.end())
                take->second->setEnabled(!m_controller->takingOver() && !m_controller->installing()
                                         && !m_controller->kernelsReading() && !m_controller->kernelListReading());
            if (view.status)
                view.status->setText(!m_controller->takingOver()  ? std::string()
                                     : m_controller->installing() ? "Getting what they need"
                                                                  : "Looking at their files");
        } else if (view.name == kList || view.name == kNone) {
            continue;
        } else if (view.offer) {
            refreshOffer(view);
        } else {
            refreshModel(view);
        }
    }
    updateGeometry();
}

void ModelCards::refreshJob(CardView& view, bool its)
{
    const Row& row = view.rows["job"];
    const auto error = m_errors.find(view.name);
    const std::string& last = m_lastRequest.model.empty() ? m_lastRequest.kernel : m_lastRequest.model;
    const bool differs = !its && !m_differing.empty() && last == view.name;
    if (its) {
        const ModelInstallProgress& p = m_controller->modelInstallState();
        const std::string file = DisplayText::modelFile(p);
        say(row.line, DisplayText::modelPhase(p) + "\n" + DisplayText::modelDetail(p) + (file.empty() ? "" : "\n" + file));
    } else if (differs) {
        std::string names;
        for (const std::string& path : m_differing)
            names += (names.empty() ? "" : ", ") + Paths::fileName(path);
        say(row.line, "In your folder, but not the published version: " + names + ".", TextRole::Caution);
    } else if (error != m_errors.end()) {
        say(row.line, error->second, TextRole::Critical);
    }
    view.buttons["cancel"]->setVisible(its);
    view.buttons["replace"]->setVisible(differs);
    view.buttons["replace"]->setEnabled(!m_controller->installing());
    static_cast<ExpanderHeader*>(view.head)->setPartShown(row.part, its || differs || error != m_errors.end());
}

std::string ModelCards::kernelHint(const std::string& kernel) const
{
    if (m_controller->kernelInstalling() == kernel)
        return "Updating";
    if (!m_controller->installedKernel(kernel))
        return "Not installed";
    if (!m_controller->kernelFits(kernel))
        return "Needs an update";
    if (!m_controller->kernelUpdate(kernel).empty())
        return "Update available";
    return m_controller->kernelForeign(kernel) ? "Not from the list" : "";
}

void ModelCards::refreshKernel(CardView& view)
{
    const std::string& kernel = view.kernel;
    const std::string version = m_controller->kernelUpdate(kernel);
    const std::string error = m_controller->kernelError(kernel);
    const bool installed = m_controller->installedKernel(kernel) != nullptr;
    const bool job = m_controller->kernelInstalling() == kernel;
    const std::string restarts = m_controller->serverActive() ? " The server restarts for it." : "";
    std::string text;
    TextRole role = TextRole::Secondary;
    if (job) {
        text = DisplayText::kernelPhase(m_controller->kernelInstallState());
    } else if (!error.empty()) {
        text = error;
        role = TextRole::Critical;
    } else if (!installed) {
        text = view.offer ? std::string() : version.empty() ? "It is not installed, and there is none for this server."
                                                            : "It is not installed." + restarts;
        role = view.offer ? TextRole::Secondary : TextRole::Caution;
        if (view.offer && !restarts.empty() && !m_controller->modelInstallRunning())
            text = "The server restarts for it once.";
    } else if (!m_controller->kernelFits(kernel)) {
        text = version.empty() ? std::string("It needs an update for this server, and there is none yet.")
                               : "It needs an update for this server. Version " + version + " is available.";
        role = TextRole::Caution;
    } else if (!version.empty()) {
        text = "Version " + version + " is available." + restarts;
    }
    if (m_controller->kernelForeign(kernel) && !job) {
        text += (text.empty() ? "" : "\n") + std::string("Not from Nibbler's list. A kernel is a program with full "
                                                         "access to this PC.");
        role = error.empty() ? TextRole::Caution : role;
    }
    say(view.rows["kernel"].line, text, role);
    PushButton* get = view.buttons["kernel"];
    get->setText(installed ? "Update" : "Install");
    get->setVisible(!job && !version.empty() && (installed || !view.offer));
    get->setEnabled(!m_controller->installing());
    view.buttons["cancelKernel"]->setVisible(job);
    static_cast<ExpanderHeader*>(view.head)->setPartShown(view.rows["kernel"].part, !text.empty());
}

ServerController::Removal ModelCards::removalOf(const CardView& view) const
{
    return { .kernel = view.kernel, .model = view.offer ? std::string() : view.name, .files = m_removeFiles };
}

void ModelCards::refreshRemove(CardView& view, bool inUse)
{
    if (!view.removeFiles)
        return;
    const bool asked = m_remove == view.name && !m_controller->installing();
    const bool kernel = m_controller->removesKernel(removalOf(view));
    std::string text;
    if (m_controller->removing() && m_removing == view.name)
        text = "Removing it";
    else if (!asked)
        text = inUse ? "Unload it first." : view.offer ? "Its kernel is deleted." : "Takes it from this server's models.";
    else if (kernel)
        text = std::string("Its kernel is deleted.") + (m_controller->serverActive() ? " The server restarts once." : "")
             + (m_controller->kernelForeign(view.kernel) ? " It cannot be downloaded again here." : "");
    else
        text = "It is no longer among this server's models.";
    if (asked && m_removeBytes == 0 && !view.offer)
        text += " Its files stay where they are.";
    say(view.rows["remove"].line, text);
    say(view.rows["removeFiles"].line, DisplayText::bytes(m_removeBytes) + " in the installation's models folder.");
    view.removeFiles->setChecked(asked && m_removeFiles);
    static_cast<ExpanderHeader*>(view.head)->setPartShown(view.rows["removeFiles"].part, asked && m_removeBytes > 0);
    view.buttons["remove"]->setVisible(!asked);
    view.buttons["remove"]->setEnabled(!m_controller->installing() && !inUse);
    view.buttons["removeNow"]->setVisible(asked);
    view.buttons["removeNow"]->setEnabled(!inUse);
    view.buttons["keep"]->setVisible(asked);
}

void ModelCards::refreshModel(CardView& view)
{
    const ModelEntry* entry = m_controller->settings().model(view.name);
    if (!entry)
        return;
    auto* head = static_cast<ExpanderHeader*>(view.head);
    const bool job = m_controller->modelInstallRunning() && m_controller->modelInstallRequest().model == view.name;
    const bool kernelJob = m_controller->kernelInstalling() == view.kernel;
    const double jobProgress = job       ? DisplayText::modelFraction(m_controller->modelInstallState())
                             : kernelJob ? DisplayText::kernelFraction(m_controller->kernelInstallState())
                                         : -1.0;
    const std::string hint = kernelHint(view.kernel);
    refreshJob(view, job);
    refreshKernel(view);
    if (!m_setup) {
        const ServerModel* now = m_controller->model(view.name);
        const bool asked = m_controller->modelBusy() == view.name;
        const bool loaded = now && now->state == ServerModel::State::Loaded;
        const bool loading = now && now->state == ServerModel::State::Loading;
        const std::string state = asked && loaded     ? std::string("Unloading")
                                : asked && !loading ? std::string("Loading")
                                                    : DisplayText::modelState(now);
        view.status->setText(state + (hint.empty() ? "" : DisplayText::kSeparator + hint));
        head->setProgress(job || kernelJob ? jobProgress : loading ? now->loadProgress() : -1.0);
        PushButton* load = view.buttons["load"];
        load->setText(loaded ? "Unload" : "Load");
        load->setKind(loaded ? PushButton::Kind::Standard : PushButton::Kind::Accent);
        load->setEnabled(m_controller->canLoad() && !loading && (loaded || m_controller->kernelFits(view.kernel)));

        const Kernel* kernel = m_controller->kernel(view.kernel);
        const auto titled = [kernel](const std::string& text) {
            return kernel ? ModelOptionsPage::withTitles(text, *kernel) : text;
        };
        const std::string error = m_controller->modelError(view.name);
        say(view.rows["error"].line, titled(error), TextRole::Critical);
        head->setPartShown(view.rows["error"].part, !error.empty());

        const ModelPlan* plan = m_controller->plan(view.name);
        const MemoryFacts facts = m_controller->memoryFor(view.kernel);
        // Without its kernel the server has only that to say.
        head->setPartShown(view.rows["memory"].part, plan && m_controller->kernelFits(view.kernel));
        if (plan)
            say(view.rows["memory"].line, plan->error.empty() ? "Needs " + MemoryView::needText(*plan, facts) + "." : titled(plan->error),
                plan->error.empty() ? TextRole::Secondary : TextRole::Caution);

        const bool isDefault = m_controller->settings().defaultName() == view.name;
        say(view.rows["default"].line, isDefault ? "Loads first, and answers requests that name no model."
                                                 : "Another one loads first, and answers requests that name no model.");
        view.buttons["default"]->setVisible(!isDefault);
    } else {
        head->setProgress(jobProgress);
    }

    say(view.rows["folder"].line, Paths::toNative(entry->dir));
    if (view.rows.contains("files")) {
        const ModelInstaller::Status files = filesOf(*entry);
        const bool known = files.present == files.files;
        const std::string state = !known ? "Files are missing or not the published ones."
                                : files.trusted == files.files ? "All there, and checked."
                                                               : "All there.";
        say(view.rows["files"].line, state, known ? TextRole::Secondary : TextRole::Caution);
        view.buttons["check"]->setText(known ? "Check" : "Repair");
        view.buttons["check"]->setEnabled(!m_controller->installing());
        if (m_setup)
            say(view.status, job ? "" : !known ? "Files are missing" : hint.empty() ? "Ready" : hint,
                known ? TextRole::Secondary : TextRole::Caution);
    } else if (m_setup) {
        view.status->setText("Added");
    }
    for (auto& [key, part] : view.buttons)
        if (key.starts_with("part:"))
            part->setEnabled(!m_controller->installing());
    // The files under a loaded model are in use.
    const ServerModel* now = m_controller->model(view.name);
    refreshRemove(view, now && now->state != ServerModel::State::Unloaded);
}

void ModelCards::refreshOffer(CardView& view)
{
    const ModelCard* its = m_controller->card(view.name);
    if (!its)
        return;
    const bool job = m_controller->modelInstallRunning() && m_controller->modelInstallRequest().model.empty()
                  && m_controller->modelInstallRequest().kernel == view.name;
    const bool kernelJob = m_controller->kernelInstalling() == view.kernel;
    const bool installed = m_controller->installedKernel(view.kernel) != nullptr;
    refreshJob(view, job);
    refreshKernel(view);
    refreshRemove(view, false);
    view.head->setProgress(job         ? DisplayText::modelFraction(m_controller->modelInstallState())
                           : kernelJob ? DisplayText::kernelFraction(m_controller->kernelInstallState())
                                       : -1.0);

    const Offer& offer = m_offers[view.name];
    const ServerController::ModelRequest request = requestFor(view.name);
    const ModelInstaller::Status files = filesOf(view.name, request);
    const std::string against = m_controller->pcFacts() ? PcCheck::objection(*its, *m_controller->pcFacts()) : std::string();
    const int64_t missing = std::max<int64_t>(0, files.bytesMissing()) + m_controller->kernelBytes(view.kernel);
    const std::string hint = installed ? kernelHint(view.kernel) : std::string();
    view.status->setTextRole(against.empty() ? TextRole::Secondary : TextRole::Caution);
    view.status->setText(job                              ? std::string()
                         : !against.empty()               ? against
                         : (files.complete() ? std::string("Files found") : DisplayText::bytes(missing) + " to download")
                               + (hint.empty() ? "" : DisplayText::kSeparator + hint));

    PushButton* get = view.buttons["download"];
    get->setText(!files.complete() ? "Download" : installed ? "Use it" : "Install");
    get->setKind(PushButton::Kind::Accent);
    get->setIcon(files.complete() ? IconSpec {} : IconSpec::svgIcon(":/nibbler/icons/download.svg", 16));
    get->setEnabled(files.files > 0 && !m_controller->installing() && (!installed || m_controller->kernelFits(view.kernel)));
    get->setVisible(!job);

    const std::vector<ModelPlace> places = m_controller->placesFor(request);
    const std::string folder = !offer.folder.empty() ? offer.folder : places.empty() ? std::string() : places.front().folder;
    say(view.rows["folder"].line, Paths::toNative(folder)
            + (offer.folder.empty() ? "\nOr choose one: a folder that has the model is used where it is." : ""));
    view.buttons["asis"]->setVisible(!offer.folder.empty() && Paths::isDir(offer.folder) && !files.complete() && !job);
    view.buttons["asis"]->setEnabled(!m_controller->installing());
    view.buttons["choose"]->setEnabled(!m_controller->installing());
}

// ---------------------------------------------------------------------
// What the buttons do
// ---------------------------------------------------------------------

ServerController::ModelRequest ModelCards::requestFor(const std::string& kernel) const
{
    ServerController::ModelRequest request;
    request.kernel = kernel;
    if (const auto it = m_offers.find(kernel); it != m_offers.end()) {
        request.folder = it->second.folder;
        request.parts.assign(it->second.parts.begin(), it->second.parts.end());
    }
    return request;
}

ServerController::ModelRequest ModelCards::requestFor(const ModelEntry& entry, const std::string& wanted) const
{
    ServerController::ModelRequest request;
    request.kernel = entry.kernel;
    request.model = entry.name;
    request.parts = m_controller->partsInUse(entry);
    if (const ModelCard* its = m_controller->card(entry.kernel); its && !wanted.empty()) {
        const auto option = [its](const std::string& name) {
            const auto it = std::find_if(its->parts.begin(), its->parts.end(), [&](const ModelPart& p) { return p.name == name; });
            return it == its->parts.end() ? std::string() : it->option;
        };
        std::erase_if(request.parts, [&](const std::string& name) { return option(name) == option(wanted); });
        request.parts.push_back(wanted);
    }
    return request;
}

const ModelInstaller::Status& ModelCards::filesOf(const ModelEntry& entry)
{
    const auto it = m_files.find(entry.name);
    return it != m_files.end() ? it->second : filesOf(entry.name, requestFor(entry));
}

const ModelInstaller::Status& ModelCards::filesOf(const std::string& card,
                                                  const ServerController::ModelRequest& request)
{
    const auto it = m_files.find(card);
    return it != m_files.end() ? it->second : m_files[card] = m_controller->inspectModel(request);
}

void ModelCards::start(ServerController::ModelRequest request)
{
    m_errors.erase(request.model.empty() ? request.kernel : request.model);
    m_differing.clear();
    m_controller->installModel(request);
    update();
}

void ModelCards::useFolder(const std::string& kernel, const std::string& picked)
{
    m_offers[kernel].folder = picked.empty() ? std::string() : m_controller->modelFolderFor(picked, kernel);
    m_errors.erase(kernel);
    m_differing.clear();
    m_files.erase(kernel);
    refresh();
}

void ModelCards::choosePart(const std::string& kernel, const std::string& part, bool on)
{
    Offer& offer = m_offers[kernel];
    offer.touched = true;
    if (on)
        offer.parts.insert(part);
    else
        offer.parts.erase(part);
    m_files.erase(kernel);
    refresh();
}

void ModelCards::download(const std::string& kernel)
{
    start(requestFor(kernel));
}

void ModelCards::useAsItIs(const std::string& kernel)
{
    ServerController::ModelRequest request = requestFor(kernel);
    if (!m_controller->installedKernel(kernel)) {
        request.asItIs = true;
        start(std::move(request));
        return;
    }
    std::string error;
    if (m_controller->addModel(request, &error))
        m_offers.erase(kernel);
    else
        m_errors[kernel] = error;
    update();
}

void ModelCards::replaceFiles()
{
    ServerController::ModelRequest request = m_lastRequest;
    request.mayReplace = true;
    start(std::move(request));
}

void ModelCards::setRemoveFiles(bool on)
{
    m_removeFiles = on;
}

void ModelCards::remove(const std::string& name)
{
    const CardView* its = view(name);
    if (!its)
        return;
    std::string error;
    if (m_controller->remove(removalOf(*its), &error))
        m_errors.erase(name);
    else
        m_errors[name] = error;
    m_remove.clear();
    m_removing = name;
    update();
}

// ---------------------------------------------------------------------
// For the tests
// ---------------------------------------------------------------------

const ModelCards::CardView* ModelCards::view(const std::string& name) const
{
    const auto it = std::find_if(m_views.begin(), m_views.end(), [&](const CardView& v) { return v.name == name; });
    return it == m_views.end() ? nullptr : &*it;
}

std::string ModelCards::cardText(const std::string& name) const
{
    const CardView* its = view(name);
    if (!its)
        return {};
    std::string out = its->status ? its->status->text() : std::string();
    for (const auto& [key, row] : its->rows)
        if (!row.part || !its->head || !static_cast<ExpanderHeader*>(its->head)->leavesOut(row.part))
            out += "\n" + key + ": " + row.line->text();
    return out;
}

bool ModelCards::hasButton(const std::string& name, const std::string& text) const
{
    const CardView* its = view(name);
    return its && std::any_of(its->buttons.begin(), its->buttons.end(), [&](const auto& b) {
        return b.second->text() == text && !b.second->isHidden() && b.second->isEnabled();
    });
}

void ModelCards::setOpen(const std::string& name, bool open)
{
    if (const CardView* its = view(name); its && its->head)
        static_cast<ExpanderHeader*>(its->head)->setOpen(open);
}

bool ModelCards::click(const std::string& name, const std::string& text)
{
    if (!hasButton(name, text))
        return false;
    for (const auto& [key, made] : view(name)->buttons) {
        if (made->text() == text && !made->isHidden() && made->isEnabled()) {
            made->clicked.emit();
            return true;
        }
    }
    return false;
}

} // namespace nibbler
