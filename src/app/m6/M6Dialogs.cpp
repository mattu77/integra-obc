#include "OutputFormatsPage.h"
#include "help/HelpMenu.h"
#include "ClipPlayersPage.h"
#include "CommunicationPage.h"
#include "DatabasePage.h"
#include "LiveInputsPage.h"
#include "VideoOutputPage.h"
#include "M6Dialogs.h"

#include "Theme.h"
#include "assets/ServerTreeModel.h"
#include "engine/EngineLink.h"

#include <QScreen>
#include <QGuiApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QTreeView>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace obc {

using gh::GhError;
using gh::GhUuid;

SaveAnswer askSaveChanges(QWidget *parent, const QString &name, bool offerIgnore, bool offerAll)
{
    QMessageBox box(QMessageBox::Warning, QObject::tr("Unsaved Scene"),
                    QObject::tr("Scene %1 has changed and is not saved.").arg(name), QMessageBox::NoButton, parent);
    auto *save = box.addButton(QObject::tr("Save"), QMessageBox::AcceptRole);
    QAbstractButton *ignore = offerIgnore ? box.addButton(QObject::tr("Ignore"), QMessageBox::ActionRole) : nullptr;
    auto *discard = box.addButton(QObject::tr("Discard"), QMessageBox::DestructiveRole);
    QAbstractButton *saveAll = offerAll ? box.addButton(QObject::tr("Save All"), QMessageBox::ActionRole) : nullptr;
    QAbstractButton *discardAll = offerAll ? box.addButton(QObject::tr("Discard All"), QMessageBox::ActionRole) : nullptr;
    auto *cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(save);
    box.setEscapeButton(cancel);
    box.exec();
    QAbstractButton *b = box.clickedButton();
    if (b == save)
        return SaveAnswer::Save;
    if (ignore && b == ignore)
        return SaveAnswer::Ignore;
    if (b == discard)
        return SaveAnswer::Discard;
    if (saveAll && b == saveAll)
        return SaveAnswer::SaveAll;
    if (discardAll && b == discardAll)
        return SaveAnswer::DiscardAll;
    return SaveAnswer::Cancel;
}

// --- Open Scene ------------------------------------------------------------------------

OpenSceneDialog::OpenSceneDialog(gh::AssetServerClient *client, const QString &folderPath, QWidget *parent)
    : QDialog(parent)
    , m_client(client)
{
    setWindowTitle(tr("Open Scene"));
    help::setHelpId(this, help::id::EditorOpenScene);
    auto *lay = new QVBoxLayout(this);
    auto *split = new QSplitter(this);
    m_model = new ServerTreeModel(client, this);
    m_tree = new QTreeView(split);
    m_tree->setModel(m_model);
    m_tree->setHeaderHidden(true);
    m_files = new QListWidget(split);
    m_files->setIconSize(QSize(16, 16));
    split->addWidget(m_tree);
    split->addWidget(m_files);
    lay->addWidget(split, 1);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, this);
    lay->addWidget(box);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto accept = [this] {
        QListWidgetItem *it = m_files->currentItem();
        if (!it)
            return;
        m_uuid = it->data(Qt::UserRole).toString();
        m_path = m_folderPath + u'/' + it->text();
        QDialog::accept();
    };
    connect(box, &QDialogButtonBox::accepted, this, accept);
    connect(m_files, &QListWidget::itemDoubleClicked, this, accept);
    connect(m_tree->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &i) { showFolder(m_model->idAt(i), m_model->pathOf(i)); });
    m_model->reload();
    if (!folderPath.isEmpty() && folderPath != QLatin1String("/"))
        m_model->revealPath(folderPath, [this](const QModelIndex &idx) {
            if (!idx.isValid())
                return;
            for (QModelIndex p = idx.parent(); p.isValid(); p = p.parent())
                m_tree->expand(p);
            m_tree->setCurrentIndex(idx);
        });
    resize(640, 460);
}

void OpenSceneDialog::showFolder(const GhUuid &folder, const QString &path)
{
    m_folderPath = path;
    m_files->clear();
    if (folder.isNull())
        return;
    m_client->listFiles(folder, this, [this, path](const GhError &e, QList<gh::FileRecord> files) {
        if (e || path != m_folderPath)
            return;
        std::sort(files.begin(), files.end(), [](const gh::FileRecord &a, const gh::FileRecord &b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        for (const gh::FileRecord &f : files) {
            if (f.type != gh::ObjectType::Scene)
                continue;
            auto *it = new QListWidgetItem(theme::icon(QStringLiteral("scene")), f.name, m_files);
            it->setData(Qt::UserRole, f.id.toEngineString());
        }
    }, gh::ObjectType::Scene);
}

// --- Import ----------------------------------------------------------------------------

fileimport::Resolution askImportConflict(QWidget *parent, const fileimport::Job &job, bool several)
{
    using R = fileimport::Resolution;
    QMessageBox box(QMessageBox::Question, QObject::tr("File already exists"),
                    QObject::tr("File %1 already exists. What do you want to do?").arg(job.destFolder + u'/' + job.name),
                    QMessageBox::NoButton, parent);
    auto *replace = box.addButton(QObject::tr("Replace"), QMessageBox::DestructiveRole);
    auto *rename = box.addButton(QObject::tr("Rename"), QMessageBox::ActionRole);
    // One item (a snapshot, UI-SS§3): Replace / Rename / Cancel only.
    QAbstractButton *replaceAll = several ? box.addButton(QObject::tr("Replace All"), QMessageBox::DestructiveRole) : nullptr;
    auto *cancel = box.addButton(QObject::tr("Cancel"), QMessageBox::RejectRole);
    QAbstractButton *cancelAll = several ? box.addButton(QObject::tr("Cancel All"), QMessageBox::RejectRole) : nullptr;
    box.setDefaultButton(rename);
    box.setEscapeButton(cancel);
    box.exec();
    QAbstractButton *b = box.clickedButton();
    if (b == replace)
        return {R::Kind::Replace, {}};
    if (b && b == replaceAll)
        return {R::Kind::ReplaceAll, {}};
    if (b && b == cancelAll)
        return {R::Kind::CancelAll, {}};
    if (b == rename) {
        bool ok = false;
        const QString n = QInputDialog::getText(parent, QObject::tr("Rename"), QObject::tr("New name:"), QLineEdit::Normal,
                                                job.name + QStringLiteral("_1"), &ok);
        if (ok && !n.trimmed().isEmpty())
            return {R::Kind::Rename, fileimport::sanitizeName(n.trimmed())};
    }
    Q_UNUSED(cancel);
    return {R::Kind::Skip, {}};
}

bool hasFbxExtensions(const CommandBackend *link)
{
    return link && link->capabilities().hasToken(QStringLiteral("fbx-import-extensions"));
}

bool hasObjTextures(const CommandBackend *link)
{
    return link && link->capabilities().hasToken(QStringLiteral("obj-mtl-textures"));
}

bool askFbxOptions(QWidget *parent, const QString &fileName, fileimport::Job *job, bool extensions)
{
    QDialog d(parent);
    d.setWindowTitle(QObject::tr("Import %1").arg(fileName));
    help::setHelpId(&d, help::id::EditorImport);
    auto *form = new QFormLayout(&d);
    auto *engine = new QComboBox(&d);
    engine->addItem(QObject::tr("Modern"), QStringLiteral("V4"));
    engine->addItem(QObject::tr("Legacy"), QStringLiteral("V3"));
    QSettings s;
    engine->setCurrentIndex(qMax(0, engine->findData(s.value(QStringLiteral("import/fbxRenderEngine"), QStringLiteral("V4")))));
    auto *textures = new QCheckBox(QObject::tr("Import textures"), &d);
    textures->setChecked(s.value(QStringLiteral("import/fbxTextures"), true).toBool());
    auto *skinning = new QCheckBox(QObject::tr("Import vertex skinning"), &d);
    skinning->setChecked(s.value(QStringLiteral("import/fbxSkinning"), true).toBool());
    skinning->setToolTip(QObject::tr("Off: skeleton nodes and everything below them are not created"));
    form->addRow(QObject::tr("Renderer"), engine);
    form->addRow(textures);
    form->addRow(skinning);
    // OBC's additions: the original does none of these.
    using Job = fileimport::Job;
    struct Extra {
        const char *key;
        QString label;
        bool Job::*field;
        QCheckBox *box = nullptr;
    };
    QList<Extra> extras{
        {"import/fbxConvertAxes", QObject::tr("Convert the file's axis system (Z-up files)"), &Job::convertAxes},
        {"import/fbxConvertUnits", QObject::tr("Convert the file's units"), &Job::convertUnits},
        {"import/fbxVertexColors", QObject::tr("Import vertex colours"), &Job::vertexColors},
        {"import/fbxVisibility", QObject::tr("Import visibility animation"), &Job::visibility},
        {"import/fbxAllTakes", QObject::tr("Import all animation takes (one director each)"), &Job::allTakes},
    };
    if (extensions) {
        auto *group = new QGroupBox(QObject::tr("Options"), &d);
        auto *gl = new QVBoxLayout(group);
        for (Extra &e : extras) {
            e.box = new QCheckBox(e.label, group);
            e.box->setChecked(s.value(QLatin1String(e.key), true).toBool());
            gl->addWidget(e.box);
        }
        form->addRow(group);
    }
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    form->addRow(box);
    QObject::connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    if (d.exec() != QDialog::Accepted)
        return false;
    job->renderEngine = engine->currentData().toString();
    job->importTextures = textures->isChecked();
    job->vertexSkinning = skinning->isChecked();
    job->extensions = extensions;
    for (const Extra &e : extras) {
        if (!e.box)
            continue;
        job->*(e.field) = e.box->isChecked();
        s.setValue(QLatin1String(e.key), e.box->isChecked());
    }
    s.setValue(QStringLiteral("import/fbxRenderEngine"), job->renderEngine);
    s.setValue(QStringLiteral("import/fbxTextures"), job->importTextures);
    s.setValue(QStringLiteral("import/fbxSkinning"), job->vertexSkinning);
    return true;
}

bool askFbxExportOptions(QWidget *parent, int scenes, assetexport::Options *options)
{
    QDialog d(parent);
    d.setWindowTitle(QObject::tr("Export %n scene(s) to FBX", nullptr, scenes));
    help::setHelpId(&d, help::id::EditorAssetExport);
    auto *form = new QFormLayout(&d);
    using Options = assetexport::Options;
    struct Row {
        const char *key;
        QString label;
        bool Options::*field;
        bool def;
        QCheckBox *box = nullptr;
    };
    QList<Row> rows{
        {"export/fbxTextures", QObject::tr("Export textures"), &Options::textures, true},
        {"export/fbxEmbed", QObject::tr("Embed the textures in the FBX file"), &Options::embed, false},
        {"export/fbxAnimation", QObject::tr("Export animation"), &Options::animation, true},
        {"export/fbxSkinning", QObject::tr("Export vertex skinning"), &Options::skinning, true},
        {"export/fbxAscii", QObject::tr("Write an ASCII file"), &Options::ascii, false},
    };
    QSettings s;
    for (Row &r : rows) {
        r.box = new QCheckBox(r.label, &d);
        r.box->setChecked(s.value(QLatin1String(r.key), r.def).toBool());
        form->addRow(r.box);
    }
    rows[1].box->setToolTip(QObject::tr("Off: the images are written as PNG files beside the FBX file"));
    rows[4].box->setToolTip(QObject::tr("Off: a binary file, which most applications expect"));
    rows[1].box->setEnabled(rows[0].box->isChecked());
    QObject::connect(rows[0].box, &QCheckBox::toggled, rows[1].box, &QWidget::setEnabled);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    form->addRow(box);
    QObject::connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    if (d.exec() != QDialog::Accepted)
        return false;
    for (const Row &r : rows) {
        options->*(r.field) = r.box->isChecked();
        s.setValue(QLatin1String(r.key), r.box->isChecked());
    }
    return true;
}

ImportDialog::ImportDialog(CommandBackend *link, const QString &destFolder, QWidget *parent)
    : QDialog(parent)
    , m_link(link)
    , m_importer(new fileimport::Importer(link, this))
    , m_cfg(new config::EngineConfig(link, this))
{
    setWindowTitle(tr("Import"));
    help::setHelpId(this, help::id::EditorImport);
    auto *lay = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    m_type = new QComboBox(this);
    for (const QString &t : fileimport::panelTypes())
        m_type->addItem(t);
    top->addWidget(new QLabel(tr("Type"), this));
    top->addWidget(m_type);
    m_path = new QLineEdit(this);
    top->addWidget(m_path, 1);
    auto *refresh = new QPushButton(theme::icon(QStringLiteral("refresh")), QString(), this);
    refresh->setToolTip(tr("Refresh"));
    top->addWidget(refresh);
    lay->addLayout(top);

    auto *split = new QSplitter(this);
    auto *left = new QWidget(split);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    m_aliases = new QListWidget(left);
    m_aliases->setMaximumHeight(90);
    m_aliases->setToolTip(tr("Path aliases (Configuration ▸ Path Aliases)"));
    ll->addWidget(m_aliases);
    m_fs = new QFileSystemModel(this);
    m_fs->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot);
    m_fs->setRootPath(QStringLiteral("/"));
    m_dirs = new QTreeView(left);
    m_dirs->setModel(m_fs);
    for (int c = 1; c < 4; ++c)
        m_dirs->hideColumn(c);
    m_dirs->setHeaderHidden(true);
    ll->addWidget(m_dirs, 1);
    m_files = new QTreeWidget(split);
    m_files->setHeaderLabels({tr("Objectname"), tr("Filename"), tr("Date")});
    m_files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_files->setRootIsDecorated(false);
    split->addWidget(left);
    split->addWidget(m_files);
    split->setStretchFactor(1, 2);
    lay->addWidget(split, 1);

    auto *opts = new QHBoxLayout;
    opts->addWidget(new QLabel(tr("Destination"), this));
    m_dest = new QLineEdit(destFolder, this);
    m_dest->setToolTip(tr("Folder on the asset server (the Asset View's current folder)"));
    opts->addWidget(m_dest, 1);
    opts->addWidget(new QLabel(tr("Compression"), this));
    m_compression = new QComboBox(this);
    m_compression->addItem(tr("Select Automatically"), QStringLiteral("DXTSMART"));
    m_compression->addItem(tr("None"), QStringLiteral("NONE"));
    m_compression->addItem(QStringLiteral("DXT1"), QStringLiteral("DXT1"));
    m_compression->addItem(QStringLiteral("DXT5"), QStringLiteral("DXT5"));
    const QString lastComp = QSettings().value(QStringLiteral("import/imageCompression"), QStringLiteral("DXTSMART")).toString();
    m_compression->setCurrentIndex(qMax(0, m_compression->findData(lastComp)));
    opts->addWidget(m_compression);
    // The original's Quality list is left out: its engine argument is not known (M6-Q4; OBC:
    // removed, user decision 2026-11-20).
    lay->addLayout(opts);
    if (hasObjTextures(link)) {
        // OBC extension: the original imports no textures with an OBJ.
        m_objTextures = new QCheckBox(tr("OBJ: import the textures of the MTL file"), this);
        m_objTextures->setChecked(QSettings().value(QStringLiteral("import/objTextures"), true).toBool());
        connect(m_objTextures, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("import/objTextures"), on); });
        lay->addWidget(m_objTextures);
    }
    auto *bottom = new QHBoxLayout;
    m_progress = new QLabel(this);
    m_progress->setWordWrap(true);
    bottom->addWidget(m_progress, 1);
    m_import = new QPushButton(tr("Import"), this);
    m_cancel = new QPushButton(tr("Close"), this);
    bottom->addWidget(m_import);
    bottom->addWidget(m_cancel);
    lay->addLayout(bottom);

    // Ctrl+1 … = the types in the list's order.
    for (int i = 0; i < fileimport::panelTypes().size(); ++i) {
        auto *sc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i)), this);
        connect(sc, &QShortcut::activated, this, [this, i] { m_type->setCurrentIndex(i); QSettings().setValue(QStringLiteral("import/lastType"), m_type->currentText()); });
    }
    connect(m_type, &QComboBox::currentIndexChanged, this, &ImportDialog::listFiles);
    // The type the user picks is kept for the next time; the engine's default type
    // (often Archives) applies only until then.
    connect(m_type, &QComboBox::activated, this, [this] { QSettings().setValue(QStringLiteral("import/lastType"), m_type->currentText()); });
    connect(refresh, &QPushButton::clicked, this, &ImportDialog::listFiles);
    connect(m_path, &QLineEdit::returnPressed, this, [this] { setDirectory(m_path->text()); });
    connect(m_dirs->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &i) {
        m_path->setText(m_fs->filePath(i));
        listFiles();
    });
    connect(m_aliases, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        QString p = it->data(Qt::UserRole).toString();
        if (p.startsWith(QLatin1String("Z:"), Qt::CaseInsensitive))
            p = p.mid(2);
        setDirectory(p);
    });
    connect(m_files, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        if (it->data(0, Qt::UserRole).toString() == QLatin1String("ARCHIVE"))
            emit openArchiveRequested(QDir(m_path->text()).filePath(it->text(1)));
    });
    connect(m_import, &QPushButton::clicked, this, &ImportDialog::startImport);
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        if (m_importer->busy())
            m_importer->cancel(); // stops after the current file
        else
            reject();
    });
    connect(m_importer, &fileimport::Importer::progress, this, [this](int i, int n, const QString &f) {
        m_progress->setText(tr("Importing %1 of %2: %3").arg(i).arg(n).arg(QFileInfo(f).fileName()));
    });
    connect(m_importer, &fileimport::Importer::engineMessage, this,
            [this](const QString &t) { m_progress->setText(m_progress->text().section(u'\n', 0, 0) + u'\n' + t); });
    m_importer->setResolver([this](const fileimport::Job &job, std::function<void(const fileimport::Resolution &)> reply) {
        reply(askImportConflict(this, job));
    });

    // Path aliases and the default type from the engine's configuration (reads only).
    QStringList keys{QStringLiteral("IMPORT_DEFAULT_TYPE"), QStringLiteral("IMPORT*PATH_DEFAULT")};
    for (int i = 1; i <= 10; ++i)
        for (const char *f : {"ALIAS", "PATH", "TYPE"})
            keys << QStringLiteral("IMPORT*%1*%2").arg(i).arg(QLatin1String(f));
    m_cfg->read(keys, [this](const QHash<QString, QString> &v) {
        for (int i = 1; i <= 10; ++i) {
            const QString alias = v.value(QStringLiteral("IMPORT*%1*ALIAS").arg(i)).remove(u'"');
            const QString path = v.value(QStringLiteral("IMPORT*%1*PATH").arg(i)).remove(u'"');
            if (alias.isEmpty() || path.isEmpty())
                continue;
            auto *it = new QListWidgetItem(QStringLiteral("%1  (%2)").arg(alias, v.value(QStringLiteral("IMPORT*%1*TYPE").arg(i))), m_aliases);
            it->setData(Qt::UserRole, path);
        }
        m_aliases->setVisible(m_aliases->count() > 0);
        const QString def = v.value(QStringLiteral("IMPORT_DEFAULT_TYPE"));
        const QString last = QSettings().value(QStringLiteral("import/lastType")).toString();
        for (int i = 0; i < m_type->count(); ++i)
            if (last.isEmpty() ? fileimport::typeWordForPanel(m_type->itemText(i)) == def : m_type->itemText(i) == last)
                m_type->setCurrentIndex(i);
        if (m_path->text().isEmpty()) {
            QString p = QSettings().value(QStringLiteral("import/lastDir")).toString();
            if (p.isEmpty()) {
                p = v.value(QStringLiteral("IMPORT*PATH_DEFAULT"));
                if (p.startsWith(QLatin1String("Z:"), Qt::CaseInsensitive))
                    p = p.mid(2);
            }
            setDirectory(p.isEmpty() ? QDir::homePath() : p);
        }
    });
    resize(900, 560);
}

void ImportDialog::setDirectory(const QString &linuxDir)
{
    m_path->setText(linuxDir);
    const QModelIndex i = m_fs->index(linuxDir);
    if (i.isValid()) {
        QSignalBlocker b(m_dirs->selectionModel());
        m_dirs->setCurrentIndex(i);
        m_dirs->scrollTo(i);
    }
    listFiles();
}

void ImportDialog::setType(const QString &panelType)
{
    m_type->setCurrentText(panelType);
}

QString ImportDialog::destination() const
{
    QString d = m_dest->text().trimmed();
    if (!d.startsWith(u'/'))
        d.prepend(u'/');
    while (d.size() > 1 && d.endsWith(u'/'))
        d.chop(1);
    return d;
}

void ImportDialog::listFiles()
{
    const int gen = ++m_gen;
    m_files->clear();
    const QString dir = m_path->text();
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        return;
    QSettings().setValue(QStringLiteral("import/lastDir"), dir);
    const QString type = fileimport::typeWordForPanel(m_type->currentText());
    auto show = [this](const QList<fileimport::ImportableFile> &listing) {
        m_listing = listing;
        for (const fileimport::ImportableFile &f : std::as_const(m_listing)) {
            // Files OBC cannot import are not listed (OBC: removed, user decision 2026-11-20).
            if (!fileimport::supportedFile(f.type, f.fileName) && f.type != QLatin1String("ARCHIVE"))
                continue;
            auto *it = new QTreeWidgetItem(m_files, {fileimport::sanitizeName(f.suggestedName), f.fileName,
                                                     QDateTime::fromSecsSinceEpoch(f.mtime).toString(QStringLiteral("yyyy-MM-dd hh:mm"))});
            it->setData(0, Qt::UserRole, f.type);
            if (f.type == QLatin1String("ARCHIVE")) {
                it->setToolTip(0, tr("Double-click to view and import the archive"));
            } else {
                it->setFlags(it->flags() | Qt::ItemIsEditable); // the asset name can be edited
            }
        }
        m_files->resizeColumnToContents(0);
    };
    if (m_link->fileTransfer()) {
        // S6 (SL§9): a remote renderer cannot read this machine's folders; the files are
        // listed here and uploaded when imported.
        show(fileimport::localImportable(dir, type));
        return;
    }
    m_link->send(fileimport::listCmd(dir, type, m_link->paths()), this, [this, gen, show](const EngineReply &r) {
        if (gen != m_gen)
            return;
        show(r.ok() ? fileimport::parseImportable(r.payload) : QList<fileimport::ImportableFile>{});
    });
}

void ImportDialog::startImport()
{
    if (m_importer->busy())
        return;
    QList<fileimport::Job> jobs;
    const QString dest = destination();
    if (dest.size() < 2) {
        m_progress->setText(tr("Choose a destination folder on the asset server."));
        return;
    }
    for (QTreeWidgetItem *it : m_files->selectedItems()) {
        const QString type = it->data(0, Qt::UserRole).toString();
        if (type == QLatin1String("ARCHIVE")) {
            emit openArchiveRequested(QDir(m_path->text()).filePath(it->text(1)));
            return;
        }
        if (!fileimport::supportedFile(type, it->text(1)))
            continue;
        fileimport::Job j;
        j.file = QDir(m_path->text()).filePath(it->text(1));
        j.type = type;
        j.destFolder = dest;
        j.name = fileimport::sanitizeName(it->text(0));
        j.compression = m_compression->currentData().toString();
        if (type == QLatin1String("GEOM") && m_objTextures && m_objTextures->isChecked() && j.file.endsWith(QLatin1String(".obj"), Qt::CaseInsensitive)) {
            j.extensions = true;
            j.mtlTextures = true;
        }
        jobs << j;
    }
    if (jobs.isEmpty()) {
        m_progress->setText(tr("Select the files to import (fonts, images, geometry and FBX scenes)."));
        return;
    }
    // One options dialog for the FBX scenes of the batch (ui §7.2, FX§1.4).
    fileimport::Job fbx;
    bool asked = false;
    for (fileimport::Job &j : jobs) {
        if (j.type != QLatin1String("SCENE"))
            continue;
        if (!asked && !askFbxOptions(this, QFileInfo(j.file).fileName(), &fbx, hasFbxExtensions(m_link)))
            return;
        asked = true;
        j.renderEngine = fbx.renderEngine;
        j.importTextures = fbx.importTextures;
        j.vertexSkinning = fbx.vertexSkinning;
        j.extensions = fbx.extensions;
        j.convertAxes = fbx.convertAxes;
        j.convertUnits = fbx.convertUnits;
        j.vertexColors = fbx.vertexColors;
        j.visibility = fbx.visibility;
        j.allTakes = fbx.allTakes;
    }
    QSettings().setValue(QStringLiteral("import/imageCompression"), m_compression->currentData());
    m_import->setEnabled(false);
    m_cancel->setText(tr("Cancel"));
    m_importer->run(jobs, QString(), [this](const QList<fileimport::Result> &results) {
        m_import->setEnabled(true);
        m_cancel->setText(tr("Close"));
        QStringList lines;
        int ok = 0;
        for (const fileimport::Result &r : results) {
            if (r.imported)
                ++ok;
            else
                lines << QStringLiteral("%1: %2").arg(QFileInfo(r.job.file).fileName(), r.error);
        }
        m_progress->setText(tr("%1 of %2 imported.").arg(ok).arg(results.size()) + (lines.isEmpty() ? QString() : u'\n' + lines.join(u'\n')));
        emit imported(results);
    });
}

// --- Archive --------------------------------------------------------------------------

namespace {
QString poolForType(int ghType)
{
    switch (ghType) {
    case gh::ObjectType::Scene:
        return QStringLiteral("SCENE");
    case gh::ObjectType::Image:
        return QStringLiteral("IMAGE");
    case gh::ObjectType::Geometry:
        return QStringLiteral("GEOM");
    case gh::ObjectType::Font:
        return QStringLiteral("FONT");
    case gh::ObjectType::Material:
        return QStringLiteral("MATERIAL");
    default:
        return {};
    }
}
} // namespace

ArchiveDialog::ArchiveDialog(CommandBackend *link, gh::AssetServerClient *client, Mode mode, QWidget *parent)
    : QDialog(parent)
    , m_link(link)
    , m_client(client)
    , m_archive(new archive::ArchiveSession(link, this))
{
    setWindowTitle(tr("Archive"));
    help::setHelpId(this, help::id::EditorArchive);
    setAcceptDrops(true);
    // Existence check through the hub (E§5.7 step 2): folder path + name + type.
    m_archive->setExistsCheck([this](const archive::Item &it, std::function<void(bool, bool)> cb) {
        if (!m_client || !m_client->isLoggedIn() || it.ghType() == 0) {
            cb(false, false);
            return;
        }
        const int type = it.ghType();
        const QString name = it.name();
        m_client->resolveFolderPath(it.folder(), this, [this, cb, type, name](const GhError &e, GhUuid folder) {
            if (e) {
                cb(false, e.is("CantGetID") || e.is("NotFound")); // no folder: the item is new
                return;
            }
            m_client->fileId(folder, name, type, this, [cb](const GhError &e2, GhUuid) {
                if (!e2)
                    cb(true, true);
                else
                    cb(false, e2.is("CantGetID"));
            });
        });
    });
    auto *lay = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    m_modeBox = new QComboBox(this);
    m_modeBox->addItems({tr("Build an archive (export)"), tr("Import an archive")});
    top->addWidget(m_modeBox);
    m_view = new QComboBox(this);
    m_view->addItems({tr("Entry Point View"), tr("Folder View")});
    top->addWidget(m_view);
    m_filter = new QComboBox(this);
    m_filter->addItem(tr("All"), QString());
    m_filter->addItem(tr("Scenes"), QStringLiteral("SCENE"));
    m_filter->addItem(tr("Geometries"), QStringLiteral("GEOM"));
    m_filter->addItem(tr("Materials"), QStringLiteral("MATERIAL"));
    m_filter->addItem(tr("Images"), QStringLiteral("IMAGE"));
    m_filter->addItem(tr("Fonts"), QStringLiteral("FONT"));
    top->addWidget(m_filter);
    auto *clear = new QPushButton(tr("Clear"), this);
    top->addWidget(clear);
    top->addStretch(1);
    lay->addLayout(top);
    auto *fileRow = new QHBoxLayout;
    m_file = new QLineEdit(this);
    m_file->setPlaceholderText(tr("Archive file (.via)"));
    m_open = new QPushButton(tr("Open…"), this);
    fileRow->addWidget(m_file, 1);
    fileRow->addWidget(m_open);
    lay->addLayout(fileRow);
    m_items = new QTreeWidget(this);
    m_items->setHeaderLabels({tr("Item"), tr("Type"), tr("Path")});
    m_items->setSelectionMode(QAbstractItemView::ExtendedSelection);
    lay->addWidget(m_items, 1);
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    lay->addWidget(m_note);
    // The original's archive Comment field is left out: the engine does not store it (OBC:
    // removed, user decision 2026-11-20).
    auto *buttons = new QHBoxLayout;
    m_importSel = new QPushButton(tr("Import Selected Items"), this);
    m_importAll = new QPushButton(tr("Import Archive"), this);
    m_save = new QPushButton(tr("Save"), this);
    auto *close = new QPushButton(tr("Close"), this);
    buttons->addStretch(1);
    for (QPushButton *b : {m_importSel, m_importAll, m_save, close})
        buttons->addWidget(b);
    lay->addLayout(buttons);

    for (int i = 0; i < 6; ++i) {
        auto *sc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i)), this);
        connect(sc, &QShortcut::activated, this, [this, i] { m_filter->setCurrentIndex(i); });
    }
    auto *ep = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_E), this);
    connect(ep, &QShortcut::activated, this, [this] { m_view->setCurrentIndex(0); });
    auto *fv = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_O), this);
    connect(fv, &QShortcut::activated, this, [this] { m_view->setCurrentIndex(1); });
    connect(m_view, &QComboBox::currentIndexChanged, this, [this] { showListing(m_listing); });
    connect(m_filter, &QComboBox::currentIndexChanged, this, [this] { showListing(m_listing); });
    connect(clear, &QPushButton::clicked, this, [this] {
        m_archive->clear([this] { refreshListing(); });
        m_openFile.clear();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_save, &QPushButton::clicked, this, &ArchiveDialog::save);
    connect(m_importAll, &QPushButton::clicked, this, [this] { importItems(false); });
    connect(m_importSel, &QPushButton::clicked, this, [this] { importItems(true); });
    connect(m_open, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Open Archive"), QSettings().value(QStringLiteral("archive/lastDir")).toString(),
                                                       tr("Archives (*.via)"));
        if (!f.isEmpty())
            openArchive(f);
    });
    connect(m_modeBox, &QComboBox::activated, this, [this](int i) { setMode(i == 0 ? Mode::Export : Mode::Import); });
    setMode(mode);
    resize(760, 520);
}

void ArchiveDialog::setMode(Mode m)
{
    // One archive at a time, shared by every client (ui §8.2).
    if (m != m_mode && (!m_listing.content.isEmpty())) {
        if (QMessageBox::question(this, tr("Archive"), tr("Discard the archive being built?")) != QMessageBox::Yes) {
            QSignalBlocker b(m_modeBox);
            m_modeBox->setCurrentIndex(m_mode == Mode::Export ? 0 : 1);
            return;
        }
        m_archive->clear();
        m_listing = {};
        m_openFile.clear();
        showListing(m_listing);
    }
    m_mode = m;
    {
        QSignalBlocker b(m_modeBox);
        m_modeBox->setCurrentIndex(m == Mode::Export ? 0 : 1);
    }
    const bool exp = m == Mode::Export;
    m_save->setVisible(exp);
    m_importAll->setVisible(!exp);
    m_importSel->setVisible(!exp);
    m_open->setVisible(!exp);
    m_file->setReadOnly(true);
    m_file->setVisible(!exp);
    m_note->setText(exp ? tr("Drag scenes, images, geometry, fonts or materials from the Asset View here, or use the Asset View's selection.")
                        : tr("Items are restored to the folders stored in the archive. Importing into a chosen folder is not available."));
    refreshListing();
}

void ArchiveDialog::openArchive(const QString &file)
{
    setMode(Mode::Import);
    m_openFile = file;
    m_file->setText(file);
    QSettings().setValue(QStringLiteral("archive/lastDir"), QFileInfo(file).absolutePath());
    m_note->setText(tr("Opening %1…").arg(QFileInfo(file).fileName()));
    m_archive->open(file, [this](const archive::ArchiveSession::Listing &l) {
        if (!l.ok)
            m_note->setText(tr("Cannot open the archive: %1").arg(l.error));
        else
            m_note->setText(tr("Items are restored to the folders stored in the archive. Importing into a chosen folder is not available."));
        showListing(l);
    });
}

void ArchiveDialog::addAssets(const QList<QPair<int, QString>> &typeAndUuid)
{
    if (m_mode != Mode::Export)
        setMode(Mode::Export);
    if (m_mode != Mode::Export)
        return;
    auto remaining = std::make_shared<int>(int(typeAndUuid.size()));
    QStringList refused;
    for (const auto &[type, uuid] : typeAndUuid) {
        const QString pool = poolForType(type);
        if (pool.isEmpty()) {
            refused << gh::objectTypeName(type);
            if (--*remaining == 0)
                refreshListing();
            continue;
        }
        m_archive->add(pool, uuid, [this, remaining](bool, const QString &) {
            if (--*remaining == 0)
                refreshListing();
        });
    }
    if (!refused.isEmpty())
        QMessageBox::information(this, tr("Archive"), tr("These items cannot be archived through the Renderer: %1").arg(refused.join(QStringLiteral(", "))));
}

void ArchiveDialog::refreshListing()
{
    m_archive->list([this](const archive::ArchiveSession::Listing &l) { showListing(l); });
}

void ArchiveDialog::showListing(const archive::ArchiveSession::Listing &l)
{
    m_listing = l;
    m_items->clear();
    const QString filter = m_filter->currentData().toString();
    const bool folderView = m_view->currentIndex() == 1;
    const QList<archive::Item> &src = folderView || l.entryPoints.isEmpty() ? l.content : l.entryPoints;
    QHash<QString, QTreeWidgetItem *> folders;
    for (const archive::Item &it : src) {
        if (!filter.isEmpty() && it.pool != filter)
            continue;
        QTreeWidgetItem *parent = nullptr;
        if (folderView && !it.isUuid()) {
            const QString f = it.folder();
            parent = folders.value(f);
            if (!parent) {
                parent = new QTreeWidgetItem(m_items, {f});
                parent->setIcon(0, theme::icon(QStringLiteral("folder")));
                parent->setExpanded(true);
                folders.insert(f, parent);
            }
        }
        auto *row = parent ? new QTreeWidgetItem(parent, {it.isUuid() ? it.path : it.name(), it.pool, it.assetPath()})
                           : new QTreeWidgetItem(m_items, {it.isUuid() ? it.path : it.name(), it.pool, it.assetPath()});
        row->setData(0, Qt::UserRole, it.word());
    }
    m_items->expandAll();
    m_items->resizeColumnToContents(0);
    m_save->setEnabled(!l.content.isEmpty());
    m_importAll->setEnabled(!m_openFile.isEmpty() && !l.content.isEmpty());
    m_importSel->setEnabled(!m_openFile.isEmpty() && !l.content.isEmpty());
}

void ArchiveDialog::save()
{
    if (m_listing.content.isEmpty())
        return;
    QString f = QFileDialog::getSaveFileName(this, tr("Save Archive"), QSettings().value(QStringLiteral("archive/lastDir")).toString(),
                                             tr("Archives (*.via)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (f.isEmpty())
        return;
    if (!f.endsWith(QLatin1String(".via"), Qt::CaseInsensitive))
        f += QStringLiteral(".via");
    // The engine overwrites silently (E§5.4): ask first.
    if (QFileInfo::exists(f)
        && QMessageBox::question(this, tr("Save Archive"), tr("%1 exists. Overwrite it?").arg(f)) != QMessageBox::Yes)
        return;
    QSettings().setValue(QStringLiteral("archive/lastDir"), QFileInfo(f).absolutePath());
    m_note->setText(tr("Writing %1…").arg(f));
    m_save->setEnabled(false);
    m_archive->store(f, [this, f](bool ok, const QString &err) {
        m_note->setText(ok ? tr("Saved %1. The archive is empty again.").arg(f) : tr("Save failed: %1").arg(err));
        refreshListing(); // STORE clears the archive
    });
}

void ArchiveDialog::importItems(bool selectedOnly)
{
    if (m_openFile.isEmpty())
        return;
    QList<archive::Item> items;
    if (selectedOnly) {
        for (QTreeWidgetItem *it : m_items->selectedItems()) {
            const QString w = it->data(0, Qt::UserRole).toString();
            if (!w.isEmpty())
                items << archive::parseItems(w);
        }
    } else {
        items = m_listing.content;
    }
    if (items.isEmpty())
        return;
    m_note->setText(tr("Checking which items exist…"));
    m_archive->plan(items, [this](archive::ImportPlan plan) {
        // Confirmation: every item with its destination and state (ui §8.4).
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Import Archive"));
        auto *l = new QVBoxLayout(&dlg);
        l->addWidget(new QLabel(tr("Items are restored to the folders stored in the archive. Existing items are replaced only when you choose Replace."), &dlg));
        auto *table = new QTreeWidget(&dlg);
        table->setHeaderLabels({tr("Item"), tr("Destination"), tr("Status")});
        table->setRootIsDecorated(false);
        QList<QComboBox *> boxes;
        for (const archive::PlanRow &r : plan.rows) {
            auto *row = new QTreeWidgetItem(table, {r.item.word(), r.item.assetPath(), QString()});
            auto *box = new QComboBox(table);
            if (r.state == archive::PlanRow::State::New) {
                box->addItem(tr("new"));
                box->setEnabled(false);
            } else {
                box->addItem(r.state == archive::PlanRow::State::Exists ? tr("exists — skip") : tr("unknown — skip"));
                if (r.state == archive::PlanRow::State::Exists)
                    box->addItem(tr("exists — replace"));
            }
            table->setItemWidget(row, 2, box);
            boxes << box;
        }
        table->resizeColumnToContents(0);
        l->addWidget(table, 1);
        auto *bb = new QDialogButtonBox(&dlg);
        auto *replaceAll = bb->addButton(tr("Replace all"), QDialogButtonBox::ActionRole);
        auto *skipAll = bb->addButton(tr("Skip all existing"), QDialogButtonBox::ActionRole);
        bb->addButton(tr("Import"), QDialogButtonBox::AcceptRole);
        bb->addButton(QDialogButtonBox::Cancel);
        connect(replaceAll, &QPushButton::clicked, &dlg, [boxes] {
            for (QComboBox *b : boxes)
                if (b->count() > 1)
                    b->setCurrentIndex(1);
        });
        connect(skipAll, &QPushButton::clicked, &dlg, [boxes] {
            for (QComboBox *b : boxes)
                b->setCurrentIndex(0);
        });
        connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        l->addWidget(bb);
        dlg.resize(680, 380);
        if (dlg.exec() != QDialog::Accepted) {
            m_note->setText(tr("Import cancelled."));
            return;
        }
        for (int i = 0; i < plan.rows.size(); ++i)
            if (plan.rows[i].state == archive::PlanRow::State::Exists)
                plan.rows[i].import = boxes[i]->currentIndex() == 1;
        if (plan.selected().isEmpty()) {
            m_note->setText(tr("Nothing to import."));
            return;
        }
        m_note->setText(tr("Importing… (the Renderer answers when the import is finished)"));
        m_importAll->setEnabled(false);
        m_importSel->setEnabled(false);
        m_archive->import(m_openFile, plan, QString(), [this](bool ok, const QString &err) {
            m_note->setText(ok ? tr("Import finished.") : tr("Import failed: %1").arg(err));
            m_openFile.clear();
            m_listing = {};
            showListing(m_listing);
        });
    });
}

void ArchiveDialog::dragEnterEvent(QDragEnterEvent *e)
{
    if (m_mode == Mode::Export && e->mimeData()->hasFormat(QString::fromLatin1(kAssetMimeType)))
        e->acceptProposedAction();
    else if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
    else
        e->ignore();
}

void ArchiveDialog::dropEvent(QDropEvent *e)
{
    if (e->mimeData()->hasFormat(QString::fromLatin1(kAssetMimeType))) {
        QList<QPair<int, QString>> items;
        for (const DraggedAsset &d : decodeDraggedAssets(e->mimeData()->data(QString::fromLatin1(kAssetMimeType))))
            items.append({d.type, d.id.toEngineString()});
        addAssets(items);
    } else {
        for (const QUrl &u : e->mimeData()->urls())
            if (u.isLocalFile() && u.toLocalFile().endsWith(QLatin1String(".via"), Qt::CaseInsensitive)) {
                openArchive(u.toLocalFile());
                break;
            }
    }
    e->acceptProposedAction();
}

// --- Configuration -----------------------------------------------------------------------

ConfigDialog::ConfigDialog(CommandBackend *link, const gh::GhServerConfig &assetServer, QWidget *parent)
    : QDialog(parent)
    , m_cfg(new config::EngineConfig(link, this))
    , m_link(link)
{
    setWindowTitle(tr("Configuration"));
    help::setHelpId(this, help::id::EditorConfiguration);
    auto *lay = new QVBoxLayout(this);
    auto *banner = new QLabel(tr("Values come from the running Renderer. Most Renderer settings take effect only after the Renderer is restarted."), this);
    banner->setWordWrap(true);
    banner->setStyleSheet(QStringLiteral("background: #3a3320; padding: 6px;"));
    lay->addWidget(banner);
    auto *split = new QSplitter(this);
    auto *left = new QWidget(split);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    auto *search = new QLineEdit(left);
    search->setPlaceholderText(tr("Search"));
    m_sections = new QListWidget(left);
    ll->addWidget(search);
    ll->addWidget(m_sections, 1);
    m_pages = new QStackedWidget(split);
    split->addWidget(left);
    split->addWidget(m_pages);
    split->setStretchFactor(1, 3);
    lay->addWidget(split, 1);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(bb);
    // Only sections with a page (OBC: the original's others are removed, user decision 2026-11-20).
    const bool obcEngine = m_link && m_link->capabilities().hasToken(QStringLiteral("config=obc"));
    const bool clipChannels = m_link && m_link->capabilities().hasToken(QStringLiteral("clip-channels"));
    for (const config::Section &s : config::sections()) {
        QWidget *page = nullptr;
        QString label = s.name;
        if (s.name == QLatin1String("Communication")) {
            // gfx-channels.md GFX§8.5: the rows OBC's renderer implements, or Viz.exe's read only.
            if (m_link && (m_link->capabilities().hasToken(QStringLiteral("config=communication")) || !obcEngine))
                page = new CommunicationPage(m_link, m_pages);
        } else if (s.name == QLatin1String("Database")) {
            auto *db = new DatabasePage(assetServer, m_link, m_pages);
            connect(this, &QDialog::finished, this, [this, db] {
                if (db->changed())
                    emit databaseChanged();
            });
            page = db;
        } else if (s.name == QLatin1String("Render Options")) {
            // OBC's reflection engine choice, offered by a renderer that can trace.
            if (m_link && m_link->capabilities().hasToken(QStringLiteral("rt-reflections")))
                page = buildReflectionsPage();
        } else if (s.name == QLatin1String("Video Input: Live Input")) {
            // live-inputs.md LI§5: OBC's source assignment (live-sources.md), or the original's keys read only.
            if (m_link && (m_link->capabilities().hasToken(QStringLiteral("live-inputs")) || !obcEngine))
                page = new LiveInputsPage(m_link, m_pages);
        } else if (s.name == QLatin1String("Video Input: Clip Input")) {
            // clip-channels.md CL§7: OBC's "Clip players" page (clip-players.md CP§4), or the original's keys read only.
            if (m_link && (clipChannels || !obcEngine)) {
                label = clipChannels ? tr("Video Input: Clip players") : s.name;
                page = new ClipPlayersPage(m_link, m_pages);
            }
        } else if (s.name == QLatin1String("Video Output")) {
            // outputs.md OO§5.6: the fill and key streams of an OBC renderer.
            if (m_link && m_link->capabilities().hasToken(QStringLiteral("video-output")))
                page = new VideoOutputPage(m_link, m_pages);
        } else if (s.name == QLatin1String("Output Formats")) {
            auto *of = new OutputFormatsPage(m_link, m_pages); // config-output-formats.md
            connect(of, &OutputFormatsPage::outputFormatChanged, this, &ConfigDialog::outputFormatChanged);
            page = of;
        } else if (!s.backendPage) {
            page = buildPage(s);
        }
        if (!page)
            continue; // this renderer has no such page: the section is not listed
        new QListWidgetItem(label, m_sections);
        help::setHelpId(page, help::configPageAnchor(label)); // F1 on a page: its section of the manual
        m_pages->addWidget(page);
    }
    connect(m_sections, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);
    connect(search, &QLineEdit::textChanged, this, [this](const QString &t) {
        for (int i = 0; i < m_sections->count(); ++i)
            m_sections->item(i)->setHidden(!m_sections->item(i)->text().contains(t, Qt::CaseInsensitive));
    });
    for (int i = 0; i < m_sections->count(); ++i)
        if (m_sections->item(i)->text() == QLatin1String("User Interface"))
            m_sections->setCurrentRow(i);
    // Room for the largest pages (Video Output, Live Input) without scrolling; never larger than
    // nine tenths of the screen the dialog opens on.
    QSize size(1180, 900);
    if (const QScreen *screen = parent && parent->screen() ? parent->screen() : QGuiApplication::primaryScreen())
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    resize(size);
}

void ConfigDialog::showSection(const QString &name)
{
    for (int i = 0; i < m_sections->count(); ++i)
        if (m_sections->item(i)->text() == name)
            m_sections->setCurrentRow(i);
}

QWidget *ConfigDialog::buildReflectionsPage()
{
    // OBC's addition (specs/render/v4/rt-reflections.md): how the reflections of the scenes'
    // Reflections switch (GLOBALS*SSR) are computed. Offered only by a renderer whose GPU can trace.
    auto *page = new QWidget(m_pages);
    auto *form = new QFormLayout(page);
    auto *combo = new QComboBox(page);
    combo->addItem(tr("Screen space (SSR)"), QStringLiteral("ssr"));
    combo->addItem(tr("Ray traced"), QStringLiteral("raytraced"));
    combo->setEnabled(false);
    auto *note = new QLabel(page);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    form->addRow(tr("Reflections"), combo);
    form->addRow(note);
    QString inUse;
    for (const QString &t : m_link->capabilities().tokens)
        if (t.startsWith(QLatin1String("reflections=")))
            inUse = t.mid(12);
    auto describe = [combo, note, inUse] {
        const QString chosen = combo->currentData().toString();
        note->setText(chosen == inUse || inUse.isEmpty()
                          ? tr("Applies to every scene with Reflections switched on. Ray traced reflections also show objects outside the picture.")
                          : tr("Saved in the renderer's configuration file. It takes effect when the renderer is started again."));
    };
    const QString key = QStringLiteral("OBC_REFLECTIONS");
    QPointer<CommandBackend> link = m_link;
    m_link->send(config::getCmd(key), this, [this, combo, describe, key, link](const EngineReply &r) {
        const int i = combo->findData(r.ok() ? r.trimmed().toLower() : QStringLiteral("ssr"));
        combo->setCurrentIndex(qMax(0, i));
        combo->setEnabled(r.ok());
        describe();
        connect(combo, &QComboBox::activated, this, [this, combo, describe, key, link] {
            if (!link)
                return;
            link->send(config::setCmd(key, combo->currentData().toString()), this, [this, describe](const EngineReply &w) {
                if (!w.ok())
                    QMessageBox::warning(this, tr("Configuration"), w.errorReason);
                describe();
            });
        });
    });
    return page;
}

QWidget *ConfigDialog::buildPage(const config::Section &s)
{
    auto *scroll = new QScrollArea(m_pages);
    scroll->setWidgetResizable(true);
    auto *page = new QWidget(scroll);
    auto *form = new QFormLayout(page);
    QStringList keys;
    QHash<QString, QLineEdit *> edits;
    // Where an editable value goes: OBC Renderer keeps the generic keys in the settings of
    // the user who runs it (the native/config group of "OBC Editor"), another renderer in
    // its own configuration file.
    const bool obcRenderer = m_link && m_link->capabilities().hasToken(QStringLiteral("config=obc"));
    const QString savedBadge = obcRenderer ? tr("saved in the OBC Editor settings") : tr("saved in the Renderer's configuration file");
    const QString savedTip = obcRenderer ? tr("OBC Renderer keeps this value in the OBC Editor settings of the user who runs it "
                                              "(group native/config), not in its configuration file.")
                                         : tr("Saved in the Renderer's configuration file.");
    for (const config::Field &f : s.fields) {
        auto *row = new QWidget(page);
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        auto *e = new QLineEdit(row);
        e->setReadOnly(!f.editable);
        rl->addWidget(e, 1);
        auto *badge = new QLabel(f.editable ? savedBadge : QStringLiteral("R"), row);
        badge->setObjectName(QStringLiteral("configBadge"));
        badge->setToolTip(f.editable ? savedTip : tr("Read only: the Renderer's value, shown for reference."));
        badge->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
        rl->addWidget(badge);
        form->addRow(f.label, row);
        keys << f.key;
        edits.insert(f.key, e);
        if (f.editable) {
            const QString key = f.key;
            connect(e, &QLineEdit::editingFinished, this, [this, e, key, obcRenderer] {
                const QString now = m_cfg->values().value(key);
                if (e->text() == now)
                    return;
                // Permanent (E§9.3): ask before every write.
                const QString where = obcRenderer ? tr("This changes the setting permanently for the user who runs the Renderer:")
                                                  : tr("This changes the Renderer's configuration file permanently:");
                if (QMessageBox::question(this, tr("Configuration"),
                                          tr("%1\nCONFIGURATION*%2 = %3\nContinue?").arg(where, key, e->text()))
                    != QMessageBox::Yes) {
                    e->setText(now);
                    return;
                }
                m_cfg->write(key, e->text(), [e](bool, const QString &v) { e->setText(v); });
            });
        }
    }
    if (s.name == QLatin1String("User Interface")) {
        // OBC Editor's own option (QSettings).
        QSettings st;
        auto *ac = new QCheckBox(tr("Script Editor Autocompletion"), page);
        ac->setChecked(st.value(QStringLiteral("scriptEditor/autocomplete"), true).toBool());
        connect(ac, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("scriptEditor/autocomplete"), on); });
        form->addRow(tr("OBC Editor"), ac);
    }
    scroll->setWidget(page);
    m_cfg->read(keys, [edits](const QHash<QString, QString> &v) {
        for (auto it = edits.cbegin(); it != edits.cend(); ++it) {
            QString text = v.value(it.key());
            if (it.key() == QLatin1String("SCENE_DEFAULTS*RENDERENGINE_VERSION"))
                text = text == QLatin1String("V3") ? tr("Legacy") : text == QLatin1String("V4") ? tr("Modern") : text;
            it.value()->setText(text);
            if (!v.contains(it.key()))
                it.value()->setPlaceholderText(tr("(not readable)"));
        }
    });
    return scroll;
}

} // namespace obc
