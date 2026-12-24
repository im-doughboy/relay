pragma Singleton
import QtQuick

// What a card's picture looks like right now, for the page that opens from it to grow from (see
// PictureGrow): where it is on the screen, and the picture itself with the size it was decoded at, so
// the page asks the picture cache for the very one the card has and it is there at once. Take it when
// the card is pressed, before anything moves. Nothing (null) while the picture isn't there yet.
QtObject {
    function seedOf(image) {
        if (!image || image.status !== Image.Ready || !(image.width > 0) || !(image.height > 0)) return null
        const r = image.mapToItem(null, 0, 0, image.width, image.height)     // null: the window
        return { x: r.x, y: r.y, width: r.width, height: r.height, source: image.source, sourceSize: image.sourceSize }
    }
}
