// 2026-12-12: filtered PlaceObject3 hid later fields in the Super Mario 63 SWF.
// Flash applies the blend mode after the filter list. The filtered button also
// has a second state, even when we do not draw its blur.
package {
    import flash.display.DisplayObject;
    import flash.display.MovieClip;
    import flash.display.SimpleButton;
    import flash.display.SwfTimeline;
    import flash.display.Sprite;
    import flash.display.BitmapData;
    import flash.display.SwfCharacter;
    import flash.display.SwfShape;
    import flash.geom.Matrix;
    import flash.display.NativePicture;
    import flash.utils.ByteArray;
    public class T_SwfFilters {
        public static function run():void {
            SwfTimeline.symbolCreate = function(id:int):DisplayObject { return null; };
            trace(SwfTimeline.create(13) == null); // a skipped character has no frames
            var button:SimpleButton = SwfTimeline.create(11) as SimpleButton;
            trace(button.upState != null, button.overState != null);
            trace((SwfTimeline.create(12) as MovieClip).getChildAt(0).blendMode);
            // no memory at all: the file's bytes go, the characters not read yet come from the file one by one
            trace("urgent", SwfTimeline.urgent(), SwfTimeline.urgent());
            // A collapsed parent has no hit area. The inverse used to map every
            // stage point to the same painted pixel during a level transition.
            var layer:Sprite = new Sprite();
            layer.addChild(SwfTimeline.create(1));
            trace(layer.hitShapeAt(5, 5));
            layer.scaleX = 0;
            trace(layer.hitShapeAt(5, 5));
            layer.scaleX = -1;
            trace(layer.hitShapeAt(-5, 5));
            // Cross a tile seam, visit the narrow final tile, evict the first,
            // and mirror the view. Hit testing uses the very same texels.
            var c:SwfCharacter = new SwfCharacter();
            c.id = 90;
            c.kind = SwfCharacter.TILED;
            c.scale = 1;
            c.width = 32771;
            c.height = 4;
            var shape:SwfShape = new SwfShape(c);
            var bd:BitmapData = new BitmapData(4, 4, true, 0);
            bd.draw(shape, new Matrix(1, 0, 0, 1, -254, 0));
            trace(bd.getPixel(1, 1) >> 16, bd.getPixel(2, 1) >> 16);
            var original:BitmapData = c.tile(0);
            for (var k:int = 1; k <= 40; k++)
                c.tile(k);
            trace(c.tile(0) == original);
            for (var i:int = 0; i <= 128; i++) {
                DisplayObject.layersBegin(); // a frame each: what one frame shows stays (T_SwfTiles)
                c.tile(i);
            }
            trace(c.tile(0) != original);
            trace(c.tile(128).getPixel(2, 1) >> 16, c.tile(0).getPixel(0, 1) >> 16);
            // (a point on an edge is in the pixel left of it, as in Flash: pixel n is asked at n + 1)
            trace(shape.hitShapeAt(32771, 1), shape.hitShapeAt(32772, 1));
            bd.draw(shape, new Matrix(-1, 0, 0, 1, 258, 0));
            trace(bd.getPixel(1, 1) >> 16, bd.getPixel(2, 1) >> 16);
            // The cropped image starts inside its cell. An empty cell
            // must never sample the adjacent image or request a file.
            // a shape filled with alpha 0 only is not drawn, but the pointer is on it (Lume's rooms, 2026-12-22)
            c.form = 3;
            var hit:SwfShape = new SwfShape(c);
            var clear:BitmapData = new BitmapData(4, 4, true, 0);
            clear.draw(hit, new Matrix(1, 0, 0, 1, -254, 0));
            trace(clear.getPixel32(1, 1), hit.hitShapeAt(32771, 1), hit.mouseHitTest(32771, 1));
            c.form = 0;
            c.width = 512;
            c.height = 10;
            c.regions = [0, 0, (6 << 8) | 3, 250 | (4 << 9)];
            trace(shape.hitShapeAt(3, 3), shape.hitShapeAt(262, 3),
                  shape.hitShapeAt(263, 3), shape.hitShapeAt(264, 7));
            var cropped:BitmapData = new BitmapData(4, 4, true, 0);
            cropped.draw(shape, new Matrix(1, 0, 0, 1, -260, -2));
            trace(cropped.getPixel(1, 1) >> 16, cropped.getPixel(2, 1) >> 16);
            // 5 pixels per row: bit 7 and bit 8 are neighbours on row 2.
            var alpha:BitmapData = new BitmapData(5, 3, true, 0);
            alpha.setPixel32(2, 1, 0x01000000);
            alpha.setPixel32(3, 1, 0xff000000);
            alpha.setPixel32(4, 2, 0x80000000);
            var bits:ByteArray = NativePicture.alphaMask(alpha);
            trace(bits.length, bits[0], bits[1]);
            // SwfCharacter.sweep: with little memory free, a picture not shown for 8 calls goes; one still shown stays
            var a:SwfCharacter = SwfTimeline.character(1);
            var shown:BitmapData = a.picture();
            for (k = 0; k < 20; k++)
                SwfCharacter.sweep(false);
            trace(a.picture() == shown); // enough memory: kept
            for (k = 0; k < 20; k++) {
                SwfCharacter.sweep(true);
                if (a.picture() != shown)
                    trace("a shown picture was dropped");
            }
            for (k = 0; k < 9; k++)
                SwfCharacter.sweep(true);
            trace(a.picture() == shown, a.picture().width == shown.width);
            // A fast scene change under pressure can fill the heap before
            // the normal eight sweeps. Keep a recent frame, retire a cold one.
            shown = a.picture();
            SwfCharacter.sweep(true, true);
            if (a.picture() != shown)
                trace("pressure dropped a picture in use");
            for (k = 0; k < 3; k++)
                SwfCharacter.sweep(true, true);
            if (a.picture() == shown)
                trace("pressure retained stale picture");
        }
    }
}
