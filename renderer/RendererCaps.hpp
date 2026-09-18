#pragma once

#include <QString>

namespace bqs {

/*!
 * What the running OpenGL implementation can do that changes how B.QS draws.
 *
 * Only capabilities that change the compositor's own algorithm belong here.
 * Anything that merely changes how the driver executes an operation - upload
 * paths, BO placement, tiling - stays inside Mesa and the kernel driver.
 */
struct RendererCaps
{
    //! Arbitrary texture sizes. Without it, surfaces go into padded textures.
    bool npotTextures = false;
    bool textureRectangle = false;
    int maxTextureSize = 0;
    //! The back buffer's age is known, so only real damage has to be repainted.
    bool bufferAge = false;
    //! A client's GPU buffer can be imported as a texture instead of copied.
    bool bufferImport = false;

    QString describe() const
    {
        return QStringLiteral("npot=%1 textureRectangle=%2 maxTextureSize=%3 bufferAge=%4 bufferImport=%5")
                .arg(npotTextures ? 1 : 0)
                .arg(textureRectangle ? 1 : 0)
                .arg(maxTextureSize)
                .arg(bufferAge ? 1 : 0)
                .arg(bufferImport ? 1 : 0);
    }
};

} // namespace bqs
