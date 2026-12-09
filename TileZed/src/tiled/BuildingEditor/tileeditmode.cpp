/*
 * Copyright 2013, Tim Baker <treectrl@users.sf.net>
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <http://www.gnu.org/licenses/>.
 */

#include "tileeditmode.h"
#include "tileeditmode_p.h"

#include "building.h"
#include "buildingdocument.h"
#include "buildingdocumentmgr.h"
#include "buildingeditorwindow.h"
#include "buildingfloor.h"
#include "ui_buildingeditorwindow.h"
#include "buildingfurnituredock.h"
#include "buildingisoview.h"
#include "buildinglayersdock.h"
#include "buildingmap.h"
#include "buildingpreferences.h"
#include "buildingtemplates.h"
#include "buildingtiles.h"
#include "buildingtilesdialog.h"
#include "buildingtilesetdock.h"
#include "buildingtiletools.h"
#include "editmodestatusbar.h"
#include "embeddedmainwindow.h"

#include "zoomable.h"
#include "tileselectionscope.h"
#include "../tilepalettewindow.h"
#include "tile.h"
#include "tilemetainfomgr.h"
#include "tileset.h"
#include "tilesetmanager.h"

#include <QAbstractListModel>
#include <QAction>
#include <QCache>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QGuiApplication>
#include <QLineEdit>
#include <QListView>
#include <QMainWindow>
#include <QScreen>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUndoStack>
#include <QVBoxLayout>

#define docman() BuildingDocumentMgr::instance()

using namespace BuildingEditor;

namespace BuildingEditor {

class FloorGrimeMaterialDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        return QSize(86, option.decorationSize.height() + option.fontMetrics.height() + 8);
    }

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
    {
        const QSize size = option->decorationSize;
        QStyledItemDelegate::initStyleOption(option, index);
        option->features |= QStyleOptionViewItem::HasDecoration;
        option->decorationSize = size;
    }
};

class FloorGrimeMaterialModel : public QAbstractListModel
{
public:
    explicit FloorGrimeMaterialModel(QListView *view) : QAbstractListModel(view), mView(view) {}

    void refresh()
    {
        beginResetModel();
        mMaterials = FloorGrimeTileTool::instance()->materials();
        mIcons.clear();
        endResetModel();
    }

    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : mMaterials.size();
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= mMaterials.size())
            return {};
        const auto &material = mMaterials.at(index.row());
        if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
            return material.name;
        if (role == Qt::ToolTipRole)
            return QStringLiteral("<span>%1</span>").arg(material.name.toHtmlEscaped());
        if (role != Qt::DecorationRole)
            return {};
        if (const QIcon *icon = mIcons.object(index.row()))
            return *icon;
        QString sheetName;
        int id;
        if (!BuildingTilesMgr::parseTileName(material.previewTile, sheetName, id))
            return {};
        auto *sheet = Tiled::Internal::TileMetaInfoMgr::instance()->tileset(sheetName);
        const auto *tile = sheet && sheet->isLoaded() ? sheet->tileAt(id) : nullptr;
        if (!tile || sheet->isMissing())
            return mView->style()->standardIcon(QStyle::SP_MessageBoxWarning);
        if (tile->image().isNull())
            return {};
        const qreal ratio = mView->devicePixelRatioF();
        auto pixmap = QPixmap::fromImage(tile->image().scaled(mView->iconSize() * ratio,
                                            Qt::KeepAspectRatio, Qt::SmoothTransformation));
        pixmap.setDevicePixelRatio(ratio);
        QIcon icon(pixmap);
        mIcons.insert(index.row(), new QIcon(icon));
        return icon;
    }

private:
    QListView *mView;
    QVector<FloorGrimeTileTool::Material> mMaterials;
    mutable QCache<int, QIcon> mIcons;
};

class FloorGrimePalette : public QDialog
{
public:
    explicit FloorGrimePalette(QWidget *parent) : QDialog(parent, Qt::Tool)
    {
        setObjectName(QStringLiteral("floorGrimePalette"));
        setWindowTitle(tr("Floor Grime Materials"));
        setAttribute(Qt::WA_ShowWithoutActivating);
        resize(395, 280);
        auto *layout = new QVBoxLayout(this);
        mFilter = new QLineEdit(this);
        mFilter->setPlaceholderText(tr("Filter materials"));
        mFilter->setClearButtonEnabled(true);
        layout->addWidget(mFilter);
        mList = new QListView(this);
        mList->setObjectName(QStringLiteral("floorGrimeMaterials"));
        mList->setViewMode(QListView::IconMode);
        mList->setMovement(QListView::Static);
        mList->setResizeMode(QListView::Adjust);
        mList->setUniformItemSizes(true);
        mList->setEditTriggers(QAbstractItemView::NoEditTriggers);
        mList->setTextElideMode(Qt::ElideMiddle);
        mList->setWordWrap(false);
        mList->setIconSize(QSize(64, 52));
        mList->setItemDelegate(new FloorGrimeMaterialDelegate(mList));
        layout->addWidget(mList);
        mList->setFocus();

        mModel = new FloorGrimeMaterialModel(mList);
        mProxy = new QSortFilterProxyModel(this);
        mProxy->setSourceModel(mModel);
        mProxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
        mList->setModel(mProxy);
        connect(mFilter, &QLineEdit::textChanged, mProxy, &QSortFilterProxyModel::setFilterFixedString);
        connect(mFilter, &QLineEdit::returnPressed, this, [this] {
            choose(mList->currentIndex().isValid() ? mList->currentIndex() : mProxy->index(0, 0));
        });
        connect(mList, &QListView::clicked, this, &FloorGrimePalette::choose);
        connect(mList, &QListView::activated, this, &FloorGrimePalette::choose);
        auto *tool = FloorGrimeTileTool::instance();
        connect(tool, &FloorGrimeTileTool::currentMaterialChanged, this, &FloorGrimePalette::showCurrent);
        const auto refreshVisible = [this] { if (isVisible()) refresh(); };
        connect(tool, &FloorGrimeTileTool::materialsChanged, this, refreshVisible);
        connect(BuildingTilesDialog::instance(), &BuildingTilesDialog::edited, this, refreshVisible);
        connect(Tiled::Internal::TileMetaInfoMgr::instance(), &Tiled::Internal::TileMetaInfoMgr::tilesetCatalogLoaded,
                this, refreshVisible);
        connect(ToolManager::instance(), &ToolManager::currentToolChanged, this, [this, tool](BaseTool *current) {
            if (current != tool)
                hide();
        });
    }

    void openAt(QWidget *button)
    {
        mFilter->clear();
        refresh();
        if (!isVisible()) {
            QPoint pos = button->mapToGlobal(QPoint(0, button->height()));
            if (auto *screen = QGuiApplication::screenAt(pos)) {
                const QRect bounds = screen->availableGeometry();
                pos.setX(qMax(bounds.left(), qMin(pos.x(), bounds.right() - width() + 1)));
                if (pos.y() + height() > bounds.bottom())
                    pos.setY(qMax(bounds.top(), button->mapToGlobal(QPoint()).y() - height()));
            }
            move(pos);
        }
        show();
        raise();
    }

private:
    void refresh()
    {
        mModel->refresh();
        showCurrent();
    }

    void showCurrent()
    {
        const int row = FloorGrimeTileTool::instance()->currentMaterialIndex();
        const auto index = mProxy->mapFromSource(mModel->index(row, 0));
        mList->setCurrentIndex(index);
        if (index.isValid())
            mList->scrollTo(index);
    }

    void choose(const QModelIndex &index)
    {
        if (isVisible() && index.isValid()) {
            FloorGrimeTileTool::instance()->selectMaterial(mProxy->mapToSource(index).row());
            hide();
        }
    }

    QLineEdit *mFilter;
    QListView *mList;
    FloorGrimeMaterialModel *mModel;
    QSortFilterProxyModel *mProxy;
};

}

/////

TileEditModeToolBar::TileEditModeToolBar(QWidget *parent) :
    QToolBar(parent),
    mCurrentDocument(0),
    mSelectionScope(new Tiled::Internal::TileSelectionScope(
                        tr("Floor"), this))
{
    setObjectName(QString::fromUtf8("TileEditModeToolBar"));
    setWindowTitle(tr("Tile ToolBar"));

    mFloorLabel = new QToolButton;
    mFloorLabel->setMinimumWidth(90);
    mFloorLabel->setAutoRaise(true);
    mFloorLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::MinimumExpanding);
    mFloorLabel->setToolTip(tr("Click to edit floors"));
    connect(mFloorLabel, &QAbstractButton::clicked,
            BuildingEditorWindow::instance(), &BuildingEditorWindow::floorsDialog);

    addAction(BuildingEditorWindow::instance()->actionIface()->actionDrawTiles);
    addAction(BuildingEditorWindow::instance()->actionIface()->actionSelectTiles);
    addAction(BuildingEditorWindow::instance()->actionIface()->actionPickTiles);
    addAction(BuildingEditorWindow::instance()->actionIface()->actionFloorGrime);
    mTilePaletteAction = addAction(QIcon(QStringLiteral(":/images/24x24/tile-palette.svg")), tr("Tile Palettes"));
    mTilePaletteAction->setObjectName(QStringLiteral("buildingTilePaletteAction"));
    mTilePaletteAction->setCheckable(true);
    mTilePaletteAction->setEnabled(false);
    addSeparator();
    addWidget(mSelectionScope->createToolButton(this, [this]() {
        QStringList names;
        if (!mCurrentDocument)
            return names;
        for (BuildingFloor *floor : mCurrentDocument->building()->floors())
            names.append(BuildingMap::layerNames(floor->level()));
        return names;
    }));
    addSeparator();
    addWidget(mFloorLabel);
    addAction(BuildingEditorWindow::instance()->actionIface()->actionUpLevel);
    addAction(BuildingEditorWindow::instance()->actionIface()->actionDownLevel);

    connect(docman(), &BuildingDocumentMgr::currentDocumentChanged,
            this, &TileEditModeToolBar::currentDocumentChanged);
}

void TileEditModeToolBar::currentDocumentChanged(BuildingDocument *doc)
{
    if (mCurrentDocument)
        mCurrentDocument->disconnect(this);

    mCurrentDocument = doc;

    if (mCurrentDocument) {
        connect(mCurrentDocument, &BuildingDocument::floorAdded,
                this, &TileEditModeToolBar::updateActions);
        connect(mCurrentDocument, &BuildingDocument::floorRemoved,
                this, &TileEditModeToolBar::updateActions);
        connect(mCurrentDocument, &BuildingDocument::currentFloorChanged,
                this, &TileEditModeToolBar::updateActions);
    }

    updateActions();
}

void TileEditModeToolBar::updateActions()
{
    if (mCurrentDocument)
        mFloorLabel->setText(tr("Floor %1/%2")
                             .arg(mCurrentDocument->currentLevel() + 1)
                             .arg(mCurrentDocument->building()->floorCount()));
    else
        mFloorLabel->setText(QString());
    mFloorLabel->setEnabled(mCurrentDocument != 0);
    BuildingEditorWindow::instance()->setTileSelectionScope(mSelectionScope);
}

/////

TileEditModePerDocumentStuff::TileEditModePerDocumentStuff(
        TileEditMode *mode, BuildingDocument *doc) :
    QObject(doc),
    mMode(mode),
    mDocument(doc),
    mIsoView(new BuildingIsoView),
    mIsoScene(new BuildingIsoScene(mIsoView))
{
    mIsoScene->setEditingTiles(true);
    mIsoView->setScene(mIsoScene);
    mIsoView->setDocument(document());

    connect(document(), &BuildingDocument::fileNameChanged, this, &TileEditModePerDocumentStuff::updateDocumentTab);
    connect(document(), &BuildingDocument::cleanChanged, this, &TileEditModePerDocumentStuff::updateDocumentTab);
    connect(document()->undoStack(), &QUndoStack::cleanChanged, this, &TileEditModePerDocumentStuff::updateDocumentTab);

    connect(ToolManager::instance(), &ToolManager::currentEditorChanged,
            this, &TileEditModePerDocumentStuff::updateActions);
}

TileEditModePerDocumentStuff::~TileEditModePerDocumentStuff()
{
    // This is added to a QTabWidget.
    // Removing a tab does not delete the page widget.
    // mIsoScene is a child of the view.
    delete mIsoView;
}

Tiled::Internal::Zoomable *TileEditModePerDocumentStuff::zoomable() const
{
    return mIsoView->zoomable();
}

void TileEditModePerDocumentStuff::activate()
{
    ToolManager::instance()->setEditor(scene());
    mMode->mTileInspector->setView(view());

    connect(view(), &BuildingIsoView::mouseCoordinateChanged,
            mMode->mStatusBar, &EditModeStatusBar::mouseCoordinateChanged);
    connect(zoomable(), &Tiled::Internal::Zoomable::scaleChanged,
            this, &TileEditModePerDocumentStuff::updateActions);

    zoomable()->connectToComboBox(mMode->mStatusBar->editorScaleComboBox);

    connect(document(), &BuildingDocument::tileSelectionChanged,
            this, &TileEditModePerDocumentStuff::updateActions);
    connect(document(), &BuildingDocument::clipboardTilesChanged,
            this, &TileEditModePerDocumentStuff::updateActions);

//    connect(document(), SIGNAL(cleanChanged()), SLOT(updateWindowTitle()));

    Ui::BuildingEditorWindow *actions = BuildingEditorWindow::instance()->actionIface();
    connect(actions->actionZoomIn, &QAction::triggered,
            this, &TileEditModePerDocumentStuff::zoomIn);
    connect(actions->actionZoomOut, &QAction::triggered,
            this, &TileEditModePerDocumentStuff::zoomOut);
    connect(actions->actionNormalSize, &QAction::triggered,
            this, &TileEditModePerDocumentStuff::zoomNormal);
}

void TileEditModePerDocumentStuff::deactivate()
{
    mMode->mTileInspector->setView(nullptr);
//    document()->disconnect(this);
//    document()->disconnect(mMode); /////
    view()->disconnect(mMode->mStatusBar);
    view()->disconnect(this);
    zoomable()->disconnect(this);

    Ui::BuildingEditorWindow *actions = BuildingEditorWindow::instance()->actionIface();
    actions->actionZoomIn->disconnect(this);
    actions->actionZoomOut->disconnect(this);
    actions->actionNormalSize->disconnect(this);

    actions->actionZoomIn->setEnabled(false);
    actions->actionZoomOut->setEnabled(false);
    actions->actionNormalSize->setEnabled(false);
}

void TileEditModePerDocumentStuff::updateDocumentTab()
{
    int tabIndex = BuildingDocumentMgr::instance()->indexOf(document());
    if (tabIndex == -1)
        return;

    QString tabText = document()->displayName();
    if (document()->isModified())
        tabText.prepend(QLatin1Char('*'));
    mMode->mTabWidget->setTabText(tabIndex, tabText);

    QString tooltipText = QDir::toNativeSeparators(document()->fileName());
    mMode->mTabWidget->setTabToolTip(tabIndex, tooltipText);
}


void TileEditModePerDocumentStuff::zoomIn()
{
    zoomable()->zoomIn();
}

void TileEditModePerDocumentStuff::zoomOut()
{
    zoomable()->zoomOut();
}

void TileEditModePerDocumentStuff::zoomNormal()
{
    zoomable()->resetZoom();
}

void TileEditModePerDocumentStuff::updateActions()
{
    if (ToolManager::instance()->currentEditor() == scene()) {
        BuildingEditorWindow::instance()->actionIface()->actionZoomIn->setEnabled(zoomable()->canZoomIn());
        BuildingEditorWindow::instance()->actionIface()->actionZoomOut->setEnabled(zoomable()->canZoomOut());
        BuildingEditorWindow::instance()->actionIface()->actionNormalSize->setEnabled(zoomable()->scale() != 1.0);
    }
}

/////

TileEditMode::TileEditMode(QObject *parent) :
    IMode(parent),
    mTabWidget(new QTabWidget),
    mStatusBar(new EditModeStatusBar(QLatin1String("TileEditModeStatusBar."))),
    mToolBar(new TileEditModeToolBar),
    mFurnitureDock(new BuildingFurnitureDock),
    mLayersDock(new BuildingLayersDock),
    mTileInspector(new BuildingTileInspector),
    mTilesetDock(new BuildingTilesetDock),
    mFirstTimeSeen(true),
    mCurrentDocument(0),
    mCurrentDocumentStuff(0)
{
    setDisplayName(tr("Tile"));
    setIcon(QIcon(QLatin1String(":/BuildingEditor/icons/mode_tile.png")));

    mMainWindow = new EmbeddedMainWindow;
    mMainWindow->setObjectName(QString::fromUtf8("TileEditMode.Widget"));

    mTabWidget->setObjectName(QString::fromUtf8("TileEditMode.TabWidget"));
    mTabWidget->setDocumentMode(true);
    mTabWidget->setTabsClosable(true);

    mStatusBar->setObjectName(QLatin1String("TileEditMode.StatusBar"));

    QVBoxLayout *vbox = new QVBoxLayout;
    vbox->setObjectName(QLatin1String("TileEditMode.VBox"));
    vbox->setContentsMargins(0, 0, 0, 0);
//    vbox->addWidget(mToolBar);
    vbox->addWidget(mTabWidget);
    vbox->setStretchFactor(mTabWidget, 1);
    vbox->addLayout(mStatusBar->statusBarLayout);
    QWidget *w = new QWidget;
    w->setObjectName(QString::fromUtf8("TileEditMode.VBoxWidget"));
    w->setLayout(vbox);

    QToolBar *commonToolBar = BuildingEditorWindow::instance()->createCommonToolBar();
    commonToolBar->setObjectName(QLatin1String("TileEditMode.CommonToolBar"));

    mMainWindow->setCentralWidget(w);
    mMainWindow->addToolBar(Qt::LeftToolBarArea, commonToolBar);
    mMainWindow->addToolBar(mToolBar);
    mMainWindow->registerDockWidget(mLayersDock);
    mMainWindow->registerDockWidget(mTileInspector);
    mMainWindow->registerDockWidget(mTilesetDock);
    mMainWindow->registerDockWidget(mFurnitureDock);
    mMainWindow->addDockWidget(Qt::RightDockWidgetArea, mLayersDock);
    mMainWindow->addDockWidget(Qt::RightDockWidgetArea, mTileInspector);
    mMainWindow->tabifyDockWidget(mLayersDock, mTileInspector);
    mTileInspector->hide();
    mMainWindow->addDockWidget(Qt::RightDockWidgetArea, mTilesetDock);
    mMainWindow->tabifyDockWidget(mTilesetDock, mFurnitureDock);

    PickTileTool::instance()->setInspectorAction(mTileInspector->toggleViewAction());
    connect(PickTileTool::instance(), &PickTileTool::inspectSquare,
            mTileInspector, &BuildingTileInspector::inspectSquare);
    connect(mTileInspector, &BuildingTileInspector::tileActivated, this,
            [this](const QString &tileName, const QString &layer) {
        mTilesetDock->buildingTilePicked(tileName, true);
        if (mCurrentDocument)
            mCurrentDocument->setCurrentLayer(layer);
    });

    connect(mTabWidget, &QTabWidget::currentChanged,
            this, &TileEditMode::currentDocumentTabChanged);
    connect(mTabWidget, &QTabWidget::tabCloseRequested,
            this, &TileEditMode::documentTabCloseRequested);

    if (mFirstTimeSeen) {
        mFirstTimeSeen = false;
        mFurnitureDock->switchTo();
        mTilesetDock->firstTimeSetup();
    }

    setWidget(mMainWindow);

    connect(BuildingEditorWindow::instance()->actionIface()->actionFloorGrime, &QAction::triggered,
            this, &TileEditMode::showFloorGrimePalette);
    connect(mToolBar->mTilePaletteAction, &QAction::triggered,
            this, &TileEditMode::updatePaletteVisibility);
    connect(mTilesetDock, &BuildingTilesetDock::addTileToPalette, this, [this](const QString &sheet, int id) {
        if (!isActive() || !mCurrentDocument)
            return;
        mToolBar->mTilePaletteAction->setChecked(true);
        updatePaletteVisibility();
        mTilePalette->addFavoriteTile(sheet, id);
    });
    if (Tiled::Internal::TilePaletteWindow::historyEnabledForEditor(QStringLiteral("BuildingEd")))
        createTilePalette();

    connect(BuildingDocumentMgr::instance(), &BuildingDocumentMgr::documentAdded,
            this, &TileEditMode::documentAdded);
    connect(BuildingDocumentMgr::instance(), &BuildingDocumentMgr::currentDocumentChanged,
            this, &TileEditMode::currentDocumentChanged);
    connect(BuildingDocumentMgr::instance(), &BuildingDocumentMgr::documentAboutToClose,
            this, &TileEditMode::documentAboutToClose);

    connect(this, &IMode::activeStateChanged, this, &TileEditMode::onActiveStateChanged);
}

#define WIDGET_STATE_VERSION 0
void TileEditMode::readSettings(QSettings &settings)
{
    settings.beginGroup(QLatin1String("TileEditMode"));
    mMainWindow->readSettings(settings);
    mFurnitureDock->readSettings(settings);
    mTilesetDock->readSettings(settings);
    settings.endGroup();
}

void TileEditMode::writeSettings(QSettings &settings)
{
    settings.beginGroup(QLatin1String("TileEditMode"));
    mMainWindow->writeSettings(settings);
    mFurnitureDock->writeSettings(settings);
    mTilesetDock->writeSettings(settings);
    settings.endGroup();
}

void TileEditMode::onActiveStateChanged(bool active)
{
    QMenu *menu = BuildingEditorWindow::instance()->actionIface()->menuViews;
    menu->clear();

    if (active) {
        mTilesetDock->firstTimeSetup();
        if (mCurrentDocumentStuff)
            mCurrentDocumentStuff->activate();

        QMap<QString,QAction*> map;
        foreach (QDockWidget *dockWidget, mMainWindow->dockWidgets()) {
            QAction *action = dockWidget->toggleViewAction();
            map[action->text()] = action;
        }
        map[mToolBar->mTilePaletteAction->text()] = mToolBar->mTilePaletteAction;
        foreach (QAction *action, map.values())
            menu->addAction(action);
        menu->addSeparator();
        foreach (QToolBar *toolBar, mMainWindow->toolBars())
            menu->addAction(toolBar->toggleViewAction());

    } else {
        if (mCurrentDocumentStuff)
            mCurrentDocumentStuff->deactivate();
    }
    updatePaletteVisibility();
}

void TileEditMode::documentAdded(BuildingDocument *doc)
{
    mFurnitureDock->switchTo();
    mTilesetDock->firstTimeSetup();
    mDocumentStuff[doc] = new TileEditModePerDocumentStuff(this, doc);

    int docIndex = BuildingDocumentMgr::instance()->indexOf(doc);
    mTabWidget->blockSignals(true);
    mTabWidget->insertTab(docIndex, mDocumentStuff[doc]->view(), doc->displayName());
    mTabWidget->blockSignals(false);
    mDocumentStuff[doc]->updateDocumentTab();

    // Hack to keep iso/tile view position + scale synched.
    emit viewAddedForDocument(doc, mDocumentStuff[doc]->view());
}

void TileEditMode::currentDocumentChanged(BuildingDocument *doc)
{
    if (mCurrentDocument) {
        if (isActive())
            mCurrentDocumentStuff->deactivate();
    }

    mCurrentDocument = doc;
    mCurrentDocumentStuff = doc ? mDocumentStuff[doc] : 0;

    if (mCurrentDocument) {
        mTabWidget->setCurrentIndex(docman()->indexOf(doc));
        if (isActive())
            mCurrentDocumentStuff->activate();
    }
    updatePaletteBrush();
    updatePaletteVisibility();
}

void TileEditMode::documentAboutToClose(int index, BuildingDocument *doc)
{
    // At this point, the document is not in the DocumentManager's list of documents.
    // Removing the current tab will cause another tab to be selected and
    // the current document to change.
    mTabWidget->removeTab(index);
    mDocumentStuff.remove(doc);
}

void TileEditMode::currentDocumentTabChanged(int index)
{
    docman()->setCurrentDocument(index);
}

void TileEditMode::documentTabCloseRequested(int index)
{
    BuildingEditorWindow::instance()->documentTabCloseRequested(index);
}

void TileEditMode::updateActions()
{
}

void TileEditMode::showFloorGrimePalette()
{
    if (!isActive() || !mCurrentDocument || !FloorGrimeTileTool::instance()->isCurrent())
        return;
    QWidget *button = mToolBar->widgetForAction(FloorGrimeTileTool::instance()->action());
    if (!mFloorGrimePalette)
        mFloorGrimePalette = new FloorGrimePalette(BuildingEditorWindow::instance());
    mFloorGrimePalette->openAt(button && button->isVisible() ? button : mTabWidget->tabBar());
}

void TileEditMode::createTilePalette()
{
    if (mTilePalette)
        return;
    using Tiled::Internal::TilePaletteWindow;
    using Tiled::Internal::TileMetaInfoMgr;
    mTilePalette = new TilePaletteWindow(QStringLiteral("BuildingEd"), BuildingEditorWindow::instance());
    auto *catalog = TileMetaInfoMgr::instance();
    mTilePalette->setTileResolver([catalog](const QString &name, int id) -> const Tiled::Tile * {
        auto *sheet = catalog->tileset(name);
        return sheet && sheet->isLoaded() && !sheet->isMissing() ? sheet->tileAt(id) : nullptr;
    });
    auto *refresh = new QTimer(mTilePalette);
    refresh->setSingleShot(true);
    connect(refresh, &QTimer::timeout, mTilePalette, [this] {
        if (mPaletteTilesDirty && mTilePalette->isVisible()) {
            mPaletteTilesDirty = false;
            mTilePalette->refreshTiles();
        }
    });
    const auto catalogChanged = [this, refresh] {
        mPaletteTilesDirty = true;
        if (mTilePalette->isVisible() && !refresh->isActive())
            refresh->start(0);
    };
    connect(catalog, &TileMetaInfoMgr::tilesetDiscoveryFinished, mTilePalette, catalogChanged);
    connect(catalog, &TileMetaInfoMgr::tilesetCatalogLoaded, mTilePalette, catalogChanged);
    connect(catalog, &TileMetaInfoMgr::tilesetAdded, mTilePalette, catalogChanged);
    connect(catalog, &TileMetaInfoMgr::tilesetRemoved, mTilePalette, catalogChanged);
    connect(Tiled::Internal::TilesetManager::instance(), &Tiled::Internal::TilesetManager::tilesetChanged,
            mTilePalette, catalogChanged);
    connect(mTilePalette, &TilePaletteWindow::visibilityChanged, this, [this](bool shown) {
        if (isActive() && mCurrentDocument)
            mToolBar->mTilePaletteAction->setChecked(shown);
    });
    connect(mTilePalette, &TilePaletteWindow::tileActivated, this, [this](const QString &sheet, int id) {
        if (!isActive() || !mCurrentDocument)
            return;
        const QString name = BuildingTilesMgr::nameForTile(sheet, id);
        if (mTilesetDock->buildingTilePicked(name, BuildingPreferences::instance()->revealPickedTileset())) {
            auto *draw = DrawTileTool::instance();
            if (draw->action()->isEnabled() && ToolManager::instance()->currentTool() != draw)
                draw->action()->trigger();
        }
    });
    auto *draw = DrawTileTool::instance();
    connect(draw, &DrawTileTool::brushChanged, this, &TileEditMode::updatePaletteBrush);
    connect(draw, &DrawTileTool::tilesPainted, mTilePalette, [this, draw] {
        if (!isActive() || !mCurrentDocument || !mTilePalette->historyEnabled())
            return;
        QString sheet;
        int id;
        if (BuildingTilesMgr::parseTileName(draw->singleTileBrush(), sheet, id))
            mTilePalette->recordUsedTile(sheet, id);
    });
}

void TileEditMode::updatePaletteBrush()
{
    if (!mTilePalette || !mTilePalette->isVisible())
        return;
    QString sheet;
    int id = -1;
    if (mCurrentDocument)
        BuildingTilesMgr::parseTileName(DrawTileTool::instance()->singleTileBrush(), sheet, id);
    mTilePalette->setCurrentTile(sheet, id);
}

void TileEditMode::updatePaletteVisibility()
{
    QAction *toggle = mToolBar->mTilePaletteAction;
    const bool available = isActive() && mCurrentDocument;
    toggle->setEnabled(available);
    if (!available || !toggle->isChecked()) {
        if (mTilePalette)
            mTilePalette->hide();
        return;
    }
    createTilePalette();
    if (!mTilePalette->isVisible()) {
        if (mPaletteTilesDirty) {
            mPaletteTilesDirty = false;
            mTilePalette->refreshTiles();
        }
        mTilePalette->show();
        mTilePalette->raise();
    }
    updatePaletteBrush();
}
