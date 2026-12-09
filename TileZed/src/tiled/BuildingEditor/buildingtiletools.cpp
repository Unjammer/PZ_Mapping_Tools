/*
 * Copyright 2012, Tim Baker <treectrl@users.sf.net>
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

#include "buildingtiletools.h"

#include "BuildingEditor/buildingtiles.h"
#include "buildingfloor.h"
#include "buildingdocument.h"
#include "buildingeditorwindow.h"
#include "buildingtemplates.h"
#include "buildingorthoview.h"
#include "buildingpreferences.h"
#include "buildingundoredo.h"

#include <QAction>
#include <QApplication>
#include <QDebug>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsPolygonItem>
#include <QLineEdit>
#include <QStyleOptionGraphicsItem>
#include <QUndoStack>

#include <cmath>

using namespace BuildingEditor;

/////

DrawTileToolCursor::DrawTileToolCursor(BuildingBaseScene *editor,
                                       QGraphicsItem *parent) :
    QGraphicsItem(parent),
    mEditor(editor)
{
    setFlag(QGraphicsItem::ItemUsesExtendedStyleOption);
}

QRectF DrawTileToolCursor::boundingRect() const
{
    return mBoundingRect;
}

void DrawTileToolCursor::paint(QPainter *painter,
                               const QStyleOptionGraphicsItem *option,
                               QWidget *)
{
    Q_UNUSED(option)
    if (!mEditor) return;
    mEditor->drawTileSelection(painter, mRegion, mColor, option->exposedRect,
                               mEditor->currentLevel());
    for (const QPair<QRegion, QColor> &roomRegion : mRoomRegions) {
        mEditor->drawTileSelection(painter, roomRegion.first,
                                   roomRegion.second,
                                   option->exposedRect,
                                   mEditor->currentLevel());
    }
}

void DrawTileToolCursor::setColor(const QColor &color)
{
    if (color != mColor) {
        mColor = color;
        update();
    }
}

void DrawTileToolCursor::setTileRegion(const QRegion &tileRgn)
{
    if (!mEditor) return;
    if (tileRgn != mRegion) {
        const QRect changedArea = tileRgn.xored(mRegion).boundingRect();
        QPolygonF polygon = mEditor->tileToScenePolygon(tileRgn.boundingRect(),
                                                        mEditor->currentLevel());
        QRectF bounds = polygon.boundingRect();

        bounds.adjust(-4, -4, 5, 5);

        if (bounds != mBoundingRect) {
            // NOTE-SCENE-CORRUPTION
            // Schedule a redraw of the current area.  Although prepareGeometryChange()
            // marks the current area as needing to be redrawn by setting the
            // paintedViewBoundingRectsNeedRepaint flag, any additional call to
            // QGraphicsScene::update will result in paintedViewBoundingRects getting
            // set the *new* location of this item before _q_processDirtyItems gets
            // called, so the current area never gets repainted.
            if (scene())
                scene()->update(mBoundingRect);

            prepareGeometryChange();
            mBoundingRect = bounds;
        }

        mRegion = tileRgn;

        update(mEditor->tileToScenePolygon(changedArea,
                                           mEditor->currentLevel()).boundingRect());
    }
}

void DrawTileToolCursor::setEditor(BuildingBaseScene *editor)
{
    mEditor = editor;
}

void DrawTileToolCursor::setRoomRegions(
        const QList<QPair<QRegion, QColor> > &regions)
{
    mRoomRegions = regions;
    update();
}

/////

DrawTileTool *DrawTileTool::mInstance = nullptr;

DrawTileTool *DrawTileTool::instance()
{
    if (!mInstance)
        mInstance = new DrawTileTool();
    return mInstance;
}

DrawTileTool::DrawTileTool() :
    BaseTool(),
    mMouseDown(false),
    mMouseMoved(false),
    mErasing(false),
    mCursor(0),
    mCapturing(false),
    mClipboardPlacement(false),
    mCaptureTiles(0),
    mClipboardPreviewTiles(0),
    mClipboardPreviewLevel(-1)
{
    updateStatusText();
}

DrawTileTool::~DrawTileTool()
{
    clearCaptureTiles();
    clearClipboardPreview();
    mInstance = nullptr;
}

void DrawTileTool::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    QPoint tilePos = mEditor->sceneToTile(event->scenePos(), mEditor->currentLevel());

    if (event->button() == Qt::RightButton) {
        if (mClipboardPlacement) {
            mClipboardPlacement = false;
            mMouseDown = false;
            clearClipboardPreview();
            mEditor->clearToolTiles();
            emit brushChanged();
            updateCursor(event->scenePos());
            updateStatusText();
            return;
        }
        if (mMouseDown) {
            mMouseDown = false;
            mErasing = controlModifier();
            updateCursor(event->scenePos());
            updateStatusText();
            return;
        }
        if (!mEditor->currentFloorContains(tilePos, 1, 1)) {
            if (mCaptureTiles) {
                clearCaptureTiles();
                emit brushChanged();
                updateCursor(event->scenePos());
            }
            return;
        }
        mMouseScenePos = event->scenePos();
        beginCapture();
        return;
    }

    mStartScenePos = event->scenePos();
    mStartTilePos = mEditor->sceneToTile(event->scenePos(), mEditor->currentLevel());
    mMouseDown = true;
    mMouseMoved = false;
    mErasing = controlModifier();
    if (!mCaptureTiles)
        mCursorTileBounds = QRect(mStartTilePos, QSize(1, 1)) & floor()->bounds(1, 1);
    updateCursor(mStartScenePos);
    updateStatusText();
}

void DrawTileTool::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    bool mouseMoved = mMouseMoved;
    if (mMouseDown && !mMouseMoved) {
        const int dragDistance = (mStartScenePos - event->scenePos()).manhattanLength();
        if (dragDistance >= QApplication::startDragDistance())
            mMouseMoved = true;
    }
    mMouseScenePos = event->scenePos();
    updateCursor(event->scenePos(), mouseMoved != mMouseMoved);
}

void DrawTileTool::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    if (mCapturing) {
        if (event->button() == Qt::RightButton)
            endCapture();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    if (mClipboardPlacement && mMouseDown) {
        mMouseDown = false;
        BuildingEditorWindow *window = BuildingEditorWindow::instance();
        if (window)
            window->pasteClipboardAt(mCursorTileBounds.topLeft());
        updateCursor(event->scenePos());
        updateStatusText();
        return;
    }
    if (mMouseDown) {
        QRect r = mCursorTileBounds & floor()->bounds(1, 1);
        if (!r.isEmpty()) {
            bool changed = false;
            FloorTileGrid *tiles = floor()->grimeAt(layerName(), r);
            QRegion rgn;
            if (!mCaptureTiles) {
                QString tileName = mErasing ? QString() : mTileName;
                changed = tiles->replace(tileName);
                rgn = QRegion(r);
            } else if (mErasing) {
                // Erase in the capture-tiles region
                changed = tiles->replace(mCaptureTilesRgn, QString());
                rgn = mCaptureTilesRgn.translated(mCursorTileBounds.topLeft()) & r;
            } else {
                QRect clipRect = r.translated(-mCursorTileBounds.topLeft());
                FloorTileGrid *clipped = mCaptureTiles->clone(clipRect, mCaptureTilesRgn);
                rgn = mCaptureTilesRgn.intersected(clipRect);
                rgn.translate(-clipRect.topLeft());
                changed = tiles->replace(rgn, QPoint(0, 0), clipped);
                delete clipped;
                rgn = mCaptureTilesRgn.translated(mCursorTileBounds.topLeft()) & r;
            }
            if (changed) {
                undoStack()->push(new PaintFloorTiles(mEditor->document(), floor(),
                                                      layerName(), rgn, r.topLeft(),
                                                      tiles,
                                                      mErasing ? "Erase Tiles"
                                                               : "Draw Tiles"));
                if (!mErasing)
                    emit tilesPainted();
            } else {
                delete tiles;
            }
        }
        mMouseDown = false;
        mErasing = controlModifier();
        updateCursor(event->scenePos());
        updateStatusText();
    }
}

void DrawTileTool::currentModifiersChanged(Qt::KeyboardModifiers modifiers)
{
    Q_UNUSED(modifiers)
    if (!mMouseDown) {
        mErasing = controlModifier();
        updateCursor(mMouseScenePos);
        updateStatusText();
    }
}

void DrawTileTool::setTile(const QString &tileName)
{
    mTileName = tileName;
    mClipboardPlacement = false;
    clearClipboardPreview();
    clearCaptureTiles();
    emit brushChanged();
}

QString DrawTileTool::singleTileBrush() const
{
    if (mClipboardPlacement || mCapturing)
        return QString();
    if (!mCaptureTiles)
        return mTileName;
    if (mCaptureTiles->size() == 1 && mCaptureTilesRgn.contains(QPoint(0, 0)))
        return mCaptureTiles->at(0);
    return QString();
}

void DrawTileTool::setCaptureTiles(FloorTileGrid *tiles, const QRegion &rgn)
{
    Q_ASSERT(tiles->bounds().contains(rgn.boundingRect()));

    mClipboardPlacement = false;
    clearClipboardPreview();
    clearCaptureTiles();
    mCaptureTiles = tiles;
    mCaptureTilesRgn = rgn/*.translated(-rgn.boundingRect().topLeft())*/;
    emit brushChanged();
    if (mEditor)
        updateCursor(mMouseScenePos);
}

void DrawTileTool::setClipboardPlacement()
{
    clearCaptureTiles();
    mClipboardPlacement = rebuildClipboardPreview();
    emit brushChanged();
    if (mEditor)
        updateCursor(mMouseScenePos);
    updateStatusText();
}

void DrawTileTool::activate()
{
    BaseTool::activate();
    updateCursor(QPointF(-100,-100));
    mEditor->addItem(mCursor);
    updateStatusText();
}

void DrawTileTool::deactivate()
{
    BaseTool::deactivate();
    if (mCursor) {
        mEditor->removeItem(mCursor);
        mCursor->setEditor(0);
        mEditor->clearToolTiles();
    }
    mMouseDown = false;
    mClipboardPlacement = false;
    clearClipboardPreview();
    emit brushChanged();
}

void DrawTileTool::beginCapture()
{
    if (mMouseDown)
        return;

    clearCaptureTiles();

    mEditor->clearToolTiles();

    mCapturing = true;
    emit brushChanged();
    mMouseDown = true;
    mMouseMoved = false;

    mStartScenePos = mMouseScenePos;
    mStartTilePos = mEditor->sceneToTile(mMouseScenePos, mEditor->currentLevel());
    mCursorTileBounds = QRect(mStartTilePos, QSize(1, 1)) & floor()->bounds(1, 1);
    updateStatusText();

    updateCursor(mMouseScenePos);
}

void DrawTileTool::endCapture()
{
    if (!mCapturing)
        return;

    if (!mMouseMoved)
        clearCaptureTiles();
    else {
        mCaptureTiles = floor()->grimeAt(layerName(), mCursorTileBounds);
        mCaptureTilesRgn = QRegion(mCaptureTiles->bounds());
    }

    mCapturing = false;
    mMouseDown = false;
    emit brushChanged();

    updateCursor(mMouseScenePos);
    updateStatusText();
}

void DrawTileTool::clearCaptureTiles()
{
    delete mCaptureTiles;
    mCaptureTiles = 0;
}

void DrawTileTool::clearClipboardPreview()
{
    if (mClipboardPreviewTiles && mEditor)
        mEditor->clearToolTiles();
    delete mClipboardPreviewTiles;
    mClipboardPreviewTiles = nullptr;
    mClipboardPreviewRegion = QRegion();
    mClipboardPreviewRoomRegions.clear();
    mClipboardPreviewLevel = -1;
}

bool DrawTileTool::rebuildClipboardPreview()
{
    clearClipboardPreview();
    if (!document())
        return false;

    const QRect bounds = document()->clipboardTilesRgn().boundingRect();
    if (bounds.isEmpty())
        return false;

    mClipboardPreviewTiles = new FloorTileGrid(bounds.width(),
                                               bounds.height());
    mClipboardPreviewRegion = document()->clipboardTilesRgn();
    mClipboardPreviewLevel = document()->currentLevel();

    const QList<BuildingDocument::ClipboardTileLayer> layers =
            document()->clipboardTileLayers();
    for (const BuildingDocument::ClipboardTileLayer &layer : layers) {
        if (!layer.tiles)
            continue;
        const int targetLevel = mClipboardPreviewLevel + layer.level
                - document()->clipboardAnchorLevel();
        if (targetLevel != mClipboardPreviewLevel)
            continue;
        const int width = qMin(bounds.width(), layer.tiles->width());
        const int height = qMin(bounds.height(), layer.tiles->height());
        for (int x = 0; x < width; ++x) {
            for (int y = 0; y < height; ++y) {
                const QString tileName = layer.tiles->at(x, y);
                if (!tileName.isEmpty())
                    mClipboardPreviewTiles->replace(x, y, tileName);
            }
        }
    }

    const QList<Room *> rooms = document()->clipboardRooms();
    QHash<int, QRegion> roomRegionsByIndex;
    const QList<BuildingDocument::ClipboardRoomLayer> roomLayers =
            document()->clipboardRoomLayers();
    for (const BuildingDocument::ClipboardRoomLayer &roomLayer : roomLayers) {
        const int targetLevel = mClipboardPreviewLevel + roomLayer.level
                - document()->clipboardAnchorLevel();
        if (targetLevel != mClipboardPreviewLevel)
            continue;
        int x = 0;
        for (const QVector<int> &column : roomLayer.rooms) {
            int y = 0;
            for (int roomIndex : column) {
                if (x < bounds.width() && y < bounds.height()
                        && roomIndex >= 0 && roomIndex < rooms.size()
                        && rooms.at(roomIndex)) {
                    roomRegionsByIndex[roomIndex] += QRect(
                                QPoint(x, y), QSize(1, 1));
                }
                ++y;
            }
            ++x;
        }
    }
    for (auto it = roomRegionsByIndex.cbegin();
         it != roomRegionsByIndex.cend(); ++it) {
        QColor color = QColor::fromRgb(rooms.at(it.key())->Color);
        color.setAlpha(96);
        mClipboardPreviewRoomRegions.append(
                    qMakePair(it.value(), color));
    }
    return !mClipboardPreviewTiles->isEmpty()
            || !mClipboardPreviewRoomRegions.isEmpty();
}

void DrawTileTool::updateCursor(const QPointF &scenePos, bool force)
{
    QPoint tilePos = mEditor->sceneToTile(scenePos, mEditor->currentLevel());
    if (!force && (tilePos == mCursorTilePos))
        return;
    mCursorTilePos = tilePos;

    if (!mCursor) {
        mCursor = new DrawTileToolCursor(mEditor);
        mCursor->setZValue(mEditor->ZVALUE_CURSOR);
    }
    mCursor->setEditor(mEditor);

    if (mClipboardPlacement) {
        if (mClipboardPreviewLevel != document()->currentLevel()
                && !rebuildClipboardPreview()) {
            mClipboardPlacement = false;
        }
    }

    if (mClipboardPlacement) {
        const QRect clipboardBounds = mClipboardPreviewRegion.boundingRect();
        mCursorTileBounds = QRect(
                    tilePos.x() - clipboardBounds.width() / 2,
                    tilePos.y() - clipboardBounds.height() / 2,
                    clipboardBounds.width(), clipboardBounds.height());
    } else if (mMouseDown) {
        mCursorTileBounds = QRect(QPoint(qMin(mStartTilePos.x(), tilePos.x()),
                                  qMin(mStartTilePos.y(), tilePos.y())),
                                  QPoint(qMax(mStartTilePos.x(), tilePos.x()),
                                  qMax(mStartTilePos.y(), tilePos.y())));
        mCursorTileBounds &= floor()->bounds(1, 1); // before updateStatusText
        updateStatusText();
    } else {
        mCursorTileBounds = QRect(tilePos, QSize(1, 1));
        mCursorTileBounds &= floor()->bounds(1, 1);
    }

    if (mCaptureTiles) {
        mCursorTileBounds.setLeft(tilePos.x() - mCaptureTiles->width() / 2);
        mCursorTileBounds.setTop(tilePos.y() - mCaptureTiles->height() / 2);
        mCursorTileBounds.setWidth(mCaptureTiles->width());
        mCursorTileBounds.setHeight(mCaptureTiles->height());

        // Set the tool-tiles to represent what would be seen if the tiles
        // were painted at the current location.
        FloorTileGrid *tiles = floor()->grimeAt(layerName(), mCursorTileBounds);
        if (mErasing)
            tiles->replace(mCaptureTilesRgn, QString());
        else
            tiles->replace(mCaptureTilesRgn, QPoint(0, 0), mCaptureTiles);
        for (int x = 0; x < mCursorTileBounds.width(); x++) {
            for (int y = 0; y < mCursorTileBounds.height(); y++) {
                // Building-generated tiles can't be replaced with nothing.
                if (tiles->at(x, y).isEmpty())
                    tiles->replace(x, y, mEditor->buildingTileAt(
                                        mCursorTileBounds.x() + x,
                                        mCursorTileBounds.y() + y));
            }
        }
        mEditor->setToolTiles(tiles, mCursorTileBounds.topLeft(), layerName());
        delete tiles;
    }

    if (mClipboardPlacement) {
        if (mClipboardPreviewTiles
                && !mClipboardPreviewTiles->isEmpty()) {
            mEditor->setToolTiles(mClipboardPreviewTiles,
                                  mCursorTileBounds.topLeft(),
                                  layerName(), true);
        } else {
            mEditor->clearToolTiles();
        }
        QList<QPair<QRegion, QColor> > roomRegions;
        for (const QPair<QRegion, QColor> &room :
             mClipboardPreviewRoomRegions) {
            roomRegions.append(qMakePair(
                        room.first.translated(mCursorTileBounds.topLeft()),
                        room.second));
        }
        mCursor->setRoomRegions(roomRegions);
        mCursor->setTileRegion(mClipboardPreviewRegion
                               .translated(mCursorTileBounds.topLeft()));
        QColor highlight = QApplication::palette().highlight().color();
        highlight.setAlpha(80);
        mCursor->setColor(highlight);
        mCursor->setVisible(true);
        return;
    }

    mCursor->setRoomRegions(QList<QPair<QRegion, QColor> >());

    mCursor->setTileRegion(mCaptureTiles ?
                               mCaptureTilesRgn.translated(mCursorTileBounds.topLeft())
                             : mCursorTileBounds);
    if (mErasing) {
        mCursor->setColor(QColor(0,0,0,64));
    } else if (mMouseDown) {
        mCursor->setColor(QColor(0,0,255,64));
    } else {
        QColor highlight = QApplication::palette().highlight().color();
        highlight.setAlpha(64);
        mCursor->setColor(highlight);
    }

    if (mCapturing && !mMouseMoved)
        mCursor->setVisible(false);
    else
        mCursor->setVisible(mMouseDown || mCaptureTiles
                            || mEditor->currentFloorContains(tilePos, 1, 1));

    if (mCapturing || mCaptureTiles)
        return;

    if (mCursorTileBounds.isEmpty()) {
        mEditor->clearToolTiles();
        return;
    }

    QRect r = mCursorTileBounds;
    FloorTileGrid tiles(r.width(), r.height());
    if (mErasing) {
        for (int x = 0; x < r.width(); x++) {
            for (int y = 0; y < r.height(); y++)
                tiles.replace(x, y, mEditor->buildingTileAt(r.x() + x, r.y() + y));
        }
    } else {
        tiles.replace(mTileName);
    }
    mEditor->setToolTiles(&tiles, mCursorTileBounds.topLeft(), layerName());
}

void DrawTileTool::updateStatusText()
{
    if (mClipboardPlacement) {
        setStatusText(tr("Left-click to place the copied building selection.  Right-click to cancel."));
    } else if (mCapturing && !mMouseMoved) {
        setStatusText(tr("Drag to capture tiles.  Release button to cancel."));
    } else if (mCapturing)
        setStatusText(tr("Width,Height = %1,%2.  Release button to capture tiles.")
                      .arg(mCursorTileBounds.width())
                      .arg(mCursorTileBounds.height()));
    else if (mMouseDown && mCaptureTiles)
        setStatusText(tr("Release to %1 tiles.  Right-click to cancel.")
                      .arg(QLatin1String(mErasing ? "erase" : "draw")));
    else if (mMouseDown)
        setStatusText(tr("Width,Height = %1,%2.  Release button to %3 tiles.  Right-click to cancel.")
                      .arg(mCursorTileBounds.width())
                      .arg(mCursorTileBounds.height())
                      .arg(QLatin1String(mErasing ? "erase" : "draw")));
    else if (controlModifier())
        setStatusText(tr("Left-click to erase tiles.  Right-click to capture tiles."));
    else
        setStatusText(tr("Left-click to draw tiles.  CTRL=erase.  Right-click to capture tiles."));
}

/////

SelectTileTool *SelectTileTool::mInstance = nullptr;

SelectTileTool *SelectTileTool::instance()
{
    if (!mInstance)
        mInstance = new SelectTileTool();
    return mInstance;
}

SelectTileTool::SelectTileTool() :
    BaseTool(),
    mSelectionMode(Replace),
    mMouseDown(false),
    mMouseMoved(false),
    mCursor(nullptr)
{
    updateStatusText();
}

void SelectTileTool::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    const Qt::MouseButton button = event->button();
    const Qt::KeyboardModifiers modifiers = event->modifiers();

    if (button == Qt::RightButton) {
        // Right-click to cancel.
        if (mMouseDown) {
            mMouseDown = false;
            updateCursor(event->scenePos());
            updateStatusText();
            return;
        }
        return;
    }

    if (button == Qt::LeftButton) {
        if (modifiers == Qt::ControlModifier) {
            mSelectionMode = Subtract;
        } else if (modifiers == Qt::ShiftModifier) {
            mSelectionMode = Add;
        } else if (modifiers == (Qt::ControlModifier | Qt::ShiftModifier)) {
            mSelectionMode = Intersect;
        } else {
            mSelectionMode = Replace;
        }

        mStartScenePos = event->scenePos();
        mStartTilePos = mEditor->sceneToTile(event->scenePos(), mEditor->currentLevel());
        mCursorTileBounds = QRect(mStartTilePos, QSize(1, 1)) & floor()->bounds(1, 1);
        mMouseDown = true;
        mMouseMoved = mSelectionMode != Replace;
        updateCursor(mStartScenePos);
        updateStatusText();
    }
}

void SelectTileTool::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    bool mouseMoved = mMouseMoved;
    if (mMouseDown && !mMouseMoved) {
        const int dragDistance = (mStartScenePos - event->scenePos()).manhattanLength();
        if (dragDistance >= QApplication::startDragDistance())
            mMouseMoved = true;
    }
    mMouseScenePos = event->scenePos();
    updateCursor(event->scenePos(), mouseMoved != mMouseMoved);
}

void SelectTileTool::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    Q_UNUSED(event)
    if (mMouseDown) {
        QRegion selection = document()->tileSelection();
        const QRect area(mCursorTileBounds);

        switch (mSelectionMode) {
        case Replace:   selection = area; break;
        case Add:       selection += area; break;
        case Subtract:  selection -= area; break;
        case Intersect: selection &= area; break;
        }

        if (!mMouseMoved)
            selection = QRegion();

        if (selection != document()->tileSelection())
            undoStack()->push(new ChangeTileSelection(document(), selection));

        mMouseDown = false;
        updateCursor(event->scenePos());
        updateStatusText();
    }
}

void SelectTileTool::currentModifiersChanged(Qt::KeyboardModifiers modifiers)
{
    Q_UNUSED(modifiers)
    if (!mMouseDown) {
        updateCursor(mMouseScenePos);
    }
}

void SelectTileTool::activate()
{
    BaseTool::activate();
    updateCursor(QPointF(-100,-100));
    mEditor->addItem(mCursor);
    updateStatusText();
}

void SelectTileTool::deactivate()
{
    BaseTool::deactivate();
    if (mCursor)
        mEditor->removeItem(mCursor);
    mMouseDown = false;
}

void SelectTileTool::updateCursor(const QPointF &scenePos, bool force)
{
    QPoint tilePos = mEditor->sceneToTile(scenePos, mEditor->currentLevel());
    if (!force && (tilePos == mCursorTilePos))
        return;
    mCursorTilePos = tilePos;

    if (!mCursor) {
        mCursor = new DrawTileToolCursor(mEditor);
        mCursor->setZValue(mEditor->ZVALUE_CURSOR);
    }
    mCursor->setEditor(mEditor);

    if (mMouseDown) {
        mCursorTileBounds = QRect(QPoint(qMin(mStartTilePos.x(), tilePos.x()),
                                  qMin(mStartTilePos.y(), tilePos.y())),
                                  QPoint(qMax(mStartTilePos.x(), tilePos.x()),
                                  qMax(mStartTilePos.y(), tilePos.y())));
        mCursorTileBounds &= floor()->bounds(1, 1);
        updateStatusText();
    } else {
        mCursorTileBounds = QRect(tilePos, QSize(1, 1));
        mCursorTileBounds &= floor()->bounds(1, 1);
    }

    mCursor->setTileRegion(mCursorTileBounds);

    if ((mMouseDown && mSelectionMode == Subtract) || (!mMouseDown && controlModifier())) {
        mCursor->setColor(QColor(0,0,0,128));
    } else {
        mCursor->setColor(QColor(0,0,255,128));
    }

    mCursor->setVisible(mMouseDown ? mMouseMoved : mEditor->currentFloorContains(tilePos, 1, 1));
}

void SelectTileTool::updateStatusText()
{
    if (mMouseDown && !mMouseMoved) {
        setStatusText(tr("Drag to modify selection.  Release button to clear selection.  Right-click to cancel."));
    } else if (mMouseDown)
        setStatusText(tr("Width,Height = %1,%2.  Right-click to cancel.")
                      .arg(mCursorTileBounds.width())
                      .arg(mCursorTileBounds.height()));
    else
        setStatusText(tr("Left-click-drag to select.  CTRL=subtract.  SHIFT=add.  CTRL+SHIFT=intersect."));
}

/////

/////

PickTileTool *PickTileTool::mInstance = nullptr;

PickTileTool *PickTileTool::instance()
{
    if (!mInstance)
        mInstance = new PickTileTool();
    return mInstance;
}

PickTileTool::PickTileTool() :
    BaseTool()
{
    setStatusText(tr("Click a tile to select it in Tilesets. With Tile Layers at Cursor open, Shift+click to hold a square."));
}

void PickTileTool::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    if ((event->modifiers() & Qt::ShiftModifier) && mInspectorAction && mInspectorAction->isChecked()) {
        emit inspectSquare(mEditor->sceneToTile(event->scenePos(), mEditor->currentLevel()));
        return;
    }
    QString tileName = mEditor->tileUnderPoint(event->scenePos().x(),
                                               event->scenePos().y());
    if (!tileName.isEmpty())
        emit tilePicked(tileName);
}

void PickTileTool::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    Q_UNUSED(event)
}

void PickTileTool::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    Q_UNUSED(event)
}

/////

FloorGrimeTileTool *FloorGrimeTileTool::mInstance = nullptr;

FloorGrimeTileTool *FloorGrimeTileTool::instance()
{
    if (!mInstance)
        mInstance = new FloorGrimeTileTool();
    return mInstance;
}

FloorGrimeTileTool::FloorGrimeTileTool() :
    BaseTool(),
    mMouseDown(false),
    mMouseMoved(false),
    mErasing(false),
    mRotating(false),
    mCursor(nullptr)
{
    connect(BuildingPreferences::instance(), &BuildingPreferences::luaFloorGrimeEnabledChanged,
            this, [this](bool enabled) {
        if (!enabled && mCustomEntry >= 0) {
            mCustomEntry = -1;
            mMouseDown = false;
            if (mRotating && mEditor)
                mEditor->setHighlightRoomLock(false);
            mRotating = false;
            updateMaterialTile();
            if (mEditor)
                updateCursor(mMouseScenePos);
            updateStatusText();
        }
        emit materialsChanged();
    });
    updateStatusText();
}

void FloorGrimeTileTool::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        // Right-click to cancel drawing/erasing.
        if (mMouseDown) {
            mMouseDown = false;
            mErasing = controlModifier();
            updateCursor(event->scenePos());
            updateStatusText();
            return;
        }
        mEditor->setHighlightRoomLock(true);
        mStartScenePos = event->scenePos();
        mStartTilePos = mEditor->sceneToTile(mStartScenePos, mEditor->currentLevel());
        mMouseMoved = true;
        mRotating = true;
        updateStatusText();
        return;
    }

    mStartScenePos = event->scenePos();
    mStartTilePos = mEditor->sceneToTile(event->scenePos(), mEditor->currentLevel());
    mMouseDown = true;
    mMouseMoved = false;
    mErasing = controlModifier();
    mCursorTileBounds = QRect(mStartTilePos, QSize(1, 1)) & floor()->bounds(1, 1);
    updateCursor(mStartScenePos);
    updateStatusText();
}

void FloorGrimeTileTool::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    bool mouseMoved = mMouseMoved;
    if (mMouseDown && !mMouseMoved) {
        const int dragDistance = (mStartScenePos - event->scenePos()).manhattanLength();
        if (dragDistance >= QApplication::startDragDistance())
            mMouseMoved = true;
    }
    mMouseScenePos = event->scenePos();
    updateCursor(event->scenePos(), mouseMoved != mMouseMoved);
}

void FloorGrimeTileTool::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    if (mRotating) {
        mRotating = false;
        mEditor->setHighlightRoomLock(false);
        updateStatusText();
    }
    if (mMouseDown) {
        QRect r = mCursorTileBounds & floor()->bounds(1, 1);
        if (!r.isEmpty() && (mErasing || !mTileName.isEmpty())) {
            FloorTileGrid *tiles = floor()->grimeAt(layerName(), r);
            if (tiles->replace(mErasing ? QString() : mTileName)) {
                undoStack()->push(new PaintFloorTiles(mEditor->document(), floor(),
                                                      layerName(), QRegion(r), r.topLeft(),
                                                      tiles,
                                                      mErasing ? "Erase Tiles"
                                                               : "Draw Tiles"));
            } else {
                delete tiles;
            }
        }
        mMouseDown = false;
        mErasing = controlModifier();
        updateCursor(event->scenePos());
        updateStatusText();
    }
}

void FloorGrimeTileTool::currentModifiersChanged(Qt::KeyboardModifiers modifiers)
{
    if (!mMouseDown) {
        mErasing = controlModifier();
        const int count = materialCount();
        if ((modifiers & Qt::ShiftModifier) && !(mModifiers & Qt::ShiftModifier) && count
                && !qobject_cast<QLineEdit *>(QApplication::focusWidget())) {
            selectMaterial((currentMaterialIndex() + 1) % count);
        } else {
            updateCursor(mMouseScenePos);
            updateStatusText();
        }
    }
    mModifiers = modifiers;
}

void FloorGrimeTileTool::registerMaterial(const QString &name, const QStringList &tiles)
{
    if (!BuildingPreferences::instance()->luaFloorGrimeEnabled()
            || name.isEmpty() || tiles.size() != BTC_GrimeFloor::EnumCount)
        return;
    mCustomEntry = mMaterialNames.indexOf(name);
    if (mCustomEntry < 0) {
        mCustomEntry = mMaterialNames.size();
        mMaterialNames.append(name);
        mMaterialTiles.append(tiles);
    } else {
        mMaterialTiles[mCustomEntry] = tiles;
    }
    updateMaterialTile();
    if (mEditor && !mMouseDown)
        updateCursor(mMouseScenePos);
    updateStatusText();
    emit materialsChanged();
}

void FloorGrimeTileTool::activate()
{
    BaseTool::activate();
    updateCursor(QPointF(-100,-100));
    mEditor->addItem(mCursor);
    updateStatusText();
}

void FloorGrimeTileTool::deactivate()
{
    BaseTool::deactivate();
    if (mRotating) {
        mEditor->setHighlightRoomLock(false);
        mRotating = false;
    }
    if (mCursor) {
        mEditor->removeItem(mCursor);
        mCursor->setEditor(nullptr);
        mEditor->clearToolTiles();
    }
    mMouseDown = false;
}

void FloorGrimeTileTool::updateCursor(const QPointF &scenePos, bool force)
{
    QPoint tilePos = mEditor->sceneToTile(scenePos, mEditor->currentLevel());
    if (mRotating) {
        tilePos = mStartTilePos;
        force = true;
    }
    if (!force && (tilePos == mCursorTilePos))
        return;
    mCursorTilePos = tilePos;

    if (!mCursor) {
        mCursor = new DrawTileToolCursor(mEditor);
        mCursor->setZValue(mEditor->ZVALUE_CURSOR);
    }
    mCursor->setEditor(mEditor);

    if (mMouseDown) {
        mCursorTileBounds = QRect(QPoint(qMin(mStartTilePos.x(), tilePos.x()),
                                  qMin(mStartTilePos.y(), tilePos.y())),
                                  QPoint(qMax(mStartTilePos.x(), tilePos.x()),
                                  qMax(mStartTilePos.y(), tilePos.y())));
        mCursorTileBounds &= floor()->bounds(1, 1);
        updateStatusText();
    } else {
        mCursorTileBounds = QRect(tilePos, QSize(1, 1));
        mCursorTileBounds &= floor()->bounds(1, 1);
        if (mRotating)
            mFloorGrime = pickGrimeEnum(scenePos);
        updateMaterialTile();
    }

    mCursor->setTileRegion(mCursorTileBounds);
    if (mErasing) {
        mCursor->setColor(QColor(0,0,0,64));
    } else if (mMouseDown) {
        mCursor->setColor(QColor(0,0,255,64));
    } else {
        QColor highlight = QApplication::palette().highlight().color();
        highlight.setAlpha(64);
        mCursor->setColor(highlight);
    }

    mCursor->setVisible(mMouseDown || mEditor->currentFloorContains(tilePos, 1, 1));

    if (mCursorTileBounds.isEmpty()) {
        mEditor->clearToolTiles();
        return;
    }

    QRect r = mCursorTileBounds;
    FloorTileGrid tiles(r.width(), r.height());
    if (mErasing) {
        for (int x = 0; x < r.width(); x++) {
            for (int y = 0; y < r.height(); y++)
                tiles.replace(x, y, mEditor->buildingTileAt(r.x() + x, r.y() + y));
        }
    } else {
        tiles.replace(mTileName);
    }
    mEditor->setToolTiles(&tiles, mCursorTileBounds.topLeft(), layerName());
}

int FloorGrimeTileTool::pickGrimeEnum(const QPointF &scenePos)
{
    QPointF p1(mStartTilePos.x() + 0.5, mStartTilePos.y() + 0.5);
    QPointF p2 = mEditor->sceneToTileF(scenePos, mEditor->currentLevel());
    qreal angle = QLineF(p1, p2).angle(); // 0 deg == +x, 90 deg == +y
    int e;
    if (angle < 45.0 / 2) {
        e = BTC_GrimeFloor::East;
    } else if (angle < 90 - 45.0 / 2) {
        e = BTC_GrimeFloor::NorthEast;
    } else if (angle < 135 - 45.0 / 2) {
        e = BTC_GrimeFloor::North;
    } else if (angle < 180 - 45.0 / 2) {
        e = BTC_GrimeFloor::NorthWest;
    } else if (angle < 225 - 45.0 / 2) {
        e = BTC_GrimeFloor::West;
    } else if (angle < 270 - 45.0 / 2) {
        e = BTC_GrimeFloor::SouthWest;
    } else if (angle < 315 - 45.0 / 2) {
        e = BTC_GrimeFloor::South;
    } else if (angle < 360 - 45.0 / 2) {
        e = BTC_GrimeFloor::SouthEast;
    } else {
        e = BTC_GrimeFloor::East;
    }
    return e;
}

void FloorGrimeTileTool::updateMaterialTile()
{
    if (mCustomEntry >= 0) {
        mTileName = mMaterialTiles.at(mCustomEntry).at(mFloorGrime);
        return;
    }
    BuildingTileCategory *cat = BuildingTilesMgr::instance()->catGrimeFloor();
    if (mFloorGrimeEntry >= cat->entryCount())
        mFloorGrimeEntry = 0;
    BuildingTileEntry *entry = cat->entry(mFloorGrimeEntry);
    mTileName = entry->isNone() ? QString() : entry->tile(mFloorGrime)->name();
}

int FloorGrimeTileTool::materialCount() const
{
    const int stock = BuildingTilesMgr::instance()->catGrimeFloor()->entryCount();
    return stock + (BuildingPreferences::instance()->luaFloorGrimeEnabled() ? mMaterialTiles.size() : 0);
}

int FloorGrimeTileTool::currentMaterialIndex() const
{
    const int stock = BuildingTilesMgr::instance()->catGrimeFloor()->entryCount();
    if (mCustomEntry >= 0)
        return stock + mCustomEntry;
    return mFloorGrimeEntry < stock ? mFloorGrimeEntry : (stock ? 0 : -1);
}

QVector<FloorGrimeTileTool::Material> FloorGrimeTileTool::materials() const
{
    auto *category = BuildingTilesMgr::instance()->catGrimeFloor();
    QVector<Material> result;
    const int count = materialCount();
    result.reserve(count);
    for (BuildingTileEntry *entry : category->entries()) {
        QString preview;
        for (int orientation = 0; orientation < entry->tileCount() && preview.isEmpty(); ++orientation)
            preview = entry->tile(orientation)->name();
        result.append(Material{preview.isEmpty() ? tr("Material %1").arg(result.size() + 1) : preview, preview});
    }
    for (int i = 0; result.size() < count; ++i)
        result.append(Material{mMaterialNames.at(i), mMaterialTiles.at(i).at(BTC_GrimeFloor::West)});
    return result;
}

void FloorGrimeTileTool::selectMaterial(int index)
{
    if (!mEditor || mMouseDown || index < 0 || index >= materialCount())
        return;
    const int stock = BuildingTilesMgr::instance()->catGrimeFloor()->entryCount();
    mCustomEntry = index < stock ? -1 : index - stock;
    mFloorGrimeEntry = index < stock ? index : 0;
    updateCursor(mMouseScenePos);
    updateStatusText();
    emit currentMaterialChanged();
}

void FloorGrimeTileTool::updateStatusText()
{
    if (mMouseDown) {
        setStatusText(tr("Width,Height = %1,%2.  Release button to %3 tiles.  Right-click to cancel.")
                      .arg(mCursorTileBounds.width())
                      .arg(mCursorTileBounds.height())
                      .arg(QLatin1String(mErasing ? "erase" : "draw")));
    } else if (mRotating) {
        setStatusText(tr("SHIFT=Cycle"));
    } else if (controlModifier()) {
        setStatusText(tr("Left-click to erase tiles."));
    } else {
        const QString controls = tr("Left-click to draw tiles.  CTRL=erase.  Right-click-drag to rotate.  SHIFT=Cycle");
        setStatusText(mCustomEntry < 0 ? controls : mMaterialNames.at(mCustomEntry) + QStringLiteral("  ") + controls);
    }
}
