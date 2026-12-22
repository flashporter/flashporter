// Hierarchical zero-allocation hitTestPoint(shapeFlag=true) and pre-exported 1-bit .mask files.
package {
    import flash.display.DisplayObject;
    import flash.display.SimpleButton;
    import flash.display.Sprite;
    import flash.display.SwfCharacter;
    import flash.display.SwfShape;
    import flash.display.SwfTimeline;
    import flash.utils.ByteArray;

    public class T_SwfHitCache {
        public static function run():void {
            SwfTimeline.deferTimelines = true;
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

            // Local (5,5) -> (93, 60); (19,1) -> (97, 32); outside (21,5) -> (93, 28); (20.1,1) -> (97, 29.8)
            trace(outer.hitTestPoint(93, 60, true), outer.hitTestPoint(97, 32, true),
                  outer.hitTestPoint(93, 28, true), outer.hitTestPoint(97, 29.8, true));

            // Mid-frame transform update: old hit becomes false, new hit becomes true.
            outer.x = 120;
            outer.rotation = 0;
            trace(outer.hitTestPoint(93, 60, true), outer.hitTestPoint(130, 57, true));

            // Collapsed ancestor never hits.
            outer.scaleX = 0;
            trace(outer.hitTestPoint(130, 57, true));
            outer.scaleX = 2;

            // 45-degree rotated clip.
            var rot45:Sprite = new Sprite();
            rot45.x = 10;
            rot45.y = 20;
            rot45.rotation = 45;
            rot45.addChild(SwfTimeline.create(1));
            trace(rot45.hitTestPoint(17.07, 27.07, true), rot45.hitTestPoint(18.49, 25.66, true),
                  rot45.hitTestPoint(1.51, 25.66, true));

            // SimpleButton inside a container.
            var btnWrap:Sprite = new Sprite();
            btnWrap.x = 200;
            btnWrap.y = 100;
            var btn:SimpleButton = SwfTimeline.create(11) as SimpleButton;
            btnWrap.addChild(btn);
            trace(btnWrap.hitTestPoint(205, 105, true), btnWrap.hitTestPoint(199, 105, true),
                  btnWrap.hitTestPoint(225, 105, true));

            // Character 91 has only 91_0.mask (no 91_0.argb): proves .mask is read without .argb.
            var maskChar:SwfCharacter = new SwfCharacter();
            maskChar.id = 91;
            maskChar.kind = SwfCharacter.TILED;
            maskChar.scale = 1;
            maskChar.width = 10;
            maskChar.height = 3;
            var maskShape:SwfShape = new SwfShape(maskChar);
            trace(maskShape.hitTestPoint(7, 1, true), maskShape.hitTestPoint(6, 1, true),
                  maskShape.hitTestPoint(2, 2, true), maskShape.hitTestPoint(9, 2, true));

            // Character 90 has 90_0.argb and no .mask: fallback still hits.
            var fbChar:SwfCharacter = new SwfCharacter();
            fbChar.id = 90;
            fbChar.kind = SwfCharacter.TILED;
            fbChar.scale = 1;
            fbChar.width = 256;
            fbChar.height = 4;
            var fbShape:SwfShape = new SwfShape(fbChar);
            trace(fbShape.hitTestPoint(2, 1, true), fbShape.hitTestPoint(2, 5, true));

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
                trace(areaShape.hitTestPoint(-1, 3, true), areaShape.hitTestPoint(-3, 3, true), areaShape.hitTestPoint(5, 3, true),
                      areaShape.hitTestPoint(-1, 5, true), areaShape.hitTestPoint(7, 3, true), areaShape.hitTestPoint(-5, 3, true));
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
            trace(invisWrap.hitTestPoint(52, 40, true), invisWrap.hitTestPoint(58, 40, true));
            invisWrap.rotation = 90;
            trace(invisWrap.hitTestPoint(41, 40, true), invisWrap.hitTestPoint(50, 49, true));
            invisWrap.scaleX = 0;
            trace(invisWrap.hitTestPoint(41, 40, true));
        }
    }
}
