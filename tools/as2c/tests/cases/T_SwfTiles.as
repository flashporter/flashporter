// The tiles of a SWF's large pictures (SwfCharacter.tile): what the picture shows now stays, whatever its number; what it
// showed before makes room. A room of Lume with more than 48 tiles read all of them again in every frame (2026-12-22).
package {
    import flash.display.BitmapData;
    import flash.display.DisplayObject;
    import flash.display.SwfCharacter;

    public class T_SwfTiles {
        private static const MANY:int = 200; // (at most 128 places before)

        public static function run():void {
            var c:SwfCharacter = new SwfCharacter();
            c.id = 94; // no files: each tile is a picture of its own of 1x1
            var first:Array = [];
            var i:int, same:int;
            DisplayObject.layersBegin();
            for (i = 0; i < MANY; i++)
                first.push(c.tile(i));
            // the next frames draw all of them again, in the same order
            for (var frame:int = 0; frame < 2; frame++) {
                DisplayObject.layersBegin();
                same = 0;
                for (i = 0; i < MANY; i++)
                    if (c.tile(i) === first[i])
                        same++;
                trace("again", same);
            }
            // another scene: the old tiles go when a new one needs a place
            DisplayObject.layersBegin();
            DisplayObject.layersBegin();
            for (i = 0; i < 20; i++)
                c.tile(MANY + i);
            same = 0;
            for (i = MANY - 1; i >= 0; i--)
                if (c.tile(i) === first[i])
                    same++;
            trace("left of the old scene, not all:", same < MANY);
            // no memory at all (SwfCharacter.urgent): what this frame has not drawn goes, the frame before's too
            DisplayObject.layersBegin();
            var now:BitmapData = c.tile(3), before:BitmapData = c.tile(4);
            DisplayObject.layersBegin();
            now = c.tile(3);
            trace("urgent", SwfCharacter.urgent(), c.tile(3) === now, c.tile(4) === before, SwfCharacter.urgent());
        }
    }
}
