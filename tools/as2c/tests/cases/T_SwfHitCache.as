// Hierarchical zero-allocation hitTestPoint(shapeFlag=true) and pre-exported 1-bit .mask files.
package {
    import flash.display.BitmapData;
    import flash.display.DisplayObject;
    import flash.display.SimpleButton;
    import flash.display.Sprite;
    import flash.display.SwfCharacter;
    import flash.display.SwfShape;
    import flash.display.SwfTimeline;
    import flash.utils.ByteArray;

    public class T_SwfHitCache {
        public static function run():void {
            SwfTimeline.symbolCreate = function(id:int):DisplayObject { return null; };

            var outer:Sprite = new Sprite();
            outer.x = 100;
            outer.y = 50;
            outer.scaleX = 2;
            outer.scaleY = 0.5;
            outer.rotation = 90;

            var inner:Sprite = new Sprite();
            inner.x = 10;
            inner.y = 4;
            inner.scaleX = -1;
            inner.scaleY = 2;
            inner.addChild(SwfTimeline.create(1)); // 20x20 painted square
            outer.addChild(inner);

            // Local (5,5) -> (93, 60); (19,1) -> (97, 32); outside (21,5) -> (93, 28); (20.5,1) -> (97, 29)
            trace(outer.hitShapeAt(93, 60), outer.hitShapeAt(97, 32),
                  outer.hitShapeAt(93, 28), outer.hitShapeAt(97, 29));

            // Mid-frame transform update: old hit becomes false, new hit becomes true.
            outer.x = 120;
            outer.rotation = 0;
            trace(outer.hitShapeAt(93, 60), outer.hitShapeAt(130, 57));

            // Collapsed ancestor never hits.
            outer.scaleX = 0;
            trace(outer.hitShapeAt(130, 57));
            outer.scaleX = 2;

            // 45-degree rotated clip.
            var rot45:Sprite = new Sprite();
            rot45.x = 10;
            rot45.y = 20;
            rot45.rotation = 45;
            rot45.addChild(SwfTimeline.create(1));
            trace(rot45.hitShapeAt(17.07, 27.07), rot45.hitShapeAt(18.49, 25.66),
                  rot45.hitShapeAt(1.51, 25.66));

            // SimpleButton inside a container.
            var btnWrap:Sprite = new Sprite();
            btnWrap.x = 200;
            btnWrap.y = 100;
            var btn:SimpleButton = SwfTimeline.create(11) as SimpleButton;
            btnWrap.addChild(btn);
            trace(btnWrap.hitShapeAt(205, 105), btnWrap.hitShapeAt(199, 105),
                  btnWrap.hitShapeAt(225, 105));

            // Character 91 has only 91_0.mask (no 91_0.argb): proves .mask is read without .argb.
            var maskChar:SwfCharacter = new SwfCharacter();
            maskChar.id = 91;
            maskChar.kind = SwfCharacter.TILED;
            maskChar.scale = 1;
            maskChar.width = 10;
            maskChar.height = 3;
            var maskShape:SwfShape = new SwfShape(maskChar);
            // (a point on an edge is in the pixel left of it, as in Flash: pixel n is asked at n + 1)
            trace(maskShape.hitShapeAt(8, 1), maskShape.hitShapeAt(7, 1),
                  maskShape.hitShapeAt(3, 2), maskShape.hitShapeAt(10, 2));

            // Character 90 has 90_0.argb and no .mask: fallback still hits.
            var fbChar:SwfCharacter = new SwfCharacter();
            fbChar.id = 90;
            fbChar.kind = SwfCharacter.TILED;
            fbChar.scale = 1;
            fbChar.width = 256;
            fbChar.height = 4;
            var fbShape:SwfShape = new SwfShape(fbChar);
            trace(fbShape.hitShapeAt(2, 1), fbShape.hitShapeAt(2, 5));

            // the area Flash picks a shape by, when its picture has transparent parts: no picture is read for it (no file 93 here)
            for (var whole:int = 0; whole < 2; whole++) {
                var area:SwfCharacter = new SwfCharacter();
                area.id = 93;
                area.kind = whole ? SwfCharacter.TILED : SwfCharacter.PICTURE;
                area.x = -4;
                area.y = 2;
                area.scale = 2;
                area.areaScale = 0.5;
                area.areaWidth = 5;
                area.areaHeight = 2;
                if (!whole) {
                    area.areaBits = new ByteArray();
                    area.areaBits.writeByte(0x12); // the first row: its cells 1 and 4
                    area.areaBits.writeByte(0);
                }
                var areaShape:SwfShape = new SwfShape(area);
                trace(areaShape.hitShapeAt(-1, 3), areaShape.hitShapeAt(-3, 3), areaShape.hitShapeAt(5, 3),
                      areaShape.hitShapeAt(-1, 5), areaShape.hitShapeAt(7, 3), areaShape.hitShapeAt(-5, 3));
            }

            // SimpleButton with invisible (alpha=0, empty regions) TILED hit-area shape.
            var emptyChar:SwfCharacter = new SwfCharacter();
            emptyChar.id = 92;
            emptyChar.kind = SwfCharacter.TILED;
            emptyChar.x = -10;
            emptyChar.y = -5;
            emptyChar.scale = 1;
            emptyChar.width = 20;
            emptyChar.height = 10;
            emptyChar.regions = [0, 0];
            var emptyShape:SwfShape = new SwfShape(emptyChar);
            emptyShape.x = 2;
            emptyShape.y = 1;
            emptyShape.scaleX = 0.5;
            emptyShape.scaleY = 2;
            var invisUp:Sprite = new Sprite();
            invisUp.addChild(emptyShape);
            var invisBtn:SimpleButton = new SimpleButton(invisUp, null, null, null);
            var invisWrap:Sprite = new Sprite();
            invisWrap.x = 50;
            invisWrap.y = 40;
            invisWrap.addChild(invisBtn);
            trace(invisWrap.hitShapeAt(52, 40), invisWrap.hitShapeAt(58, 40));
            invisWrap.rotation = 90;
            trace(invisWrap.hitShapeAt(41, 40), invisWrap.hitShapeAt(50, 49));
            invisWrap.scaleX = 0;
            trace(invisWrap.hitShapeAt(41, 40));
            // a shape that is never seen (all alpha 0) cuts as a mask: the ground of You Only Live Once (2026-12-24)
            var under:Sprite = new Sprite(), ground:Sprite = new Sprite();
            ground.graphics.beginFill(0x804020);
            ground.graphics.drawRect(0, 0, 50, 50);
            under.addChild(ground);
            var unseen:SwfCharacter = SwfTimeline.character(1), form:int = unseen.form;
            unseen.form = SwfCharacter.FORM_HIT;
            for (var turned:int = 0; turned < 2; turned++) {
                var cut:DisplayObject = SwfTimeline.create(1);
                cut.rotation = turned * 30; // (turned: no upright rectangle)
                cut.x = 10;
                under.addChild(cut);
                ground.mask = cut;
                var seen:BitmapData = new BitmapData(50, 50, true, 0);
                seen.draw(under);
                trace(seen.getPixel32(15, 10).toString(16), seen.getPixel32(45, 45));
            }
            unseen.form = form;
        }
    }
}
