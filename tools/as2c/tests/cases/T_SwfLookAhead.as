// The first advancing frame must not open fifty frames of assets at once.
// Follow the half-open ranges, including a jump and the last frame.
package {
    import flash.display.Sprite;
    import flash.display.SwfCharacter;
    import flash.display.SwfClip;
    import flash.display.SwfFrames;
    import flash.utils.ByteArray;

    public class T_SwfLookAhead {
        public static function run():void {
            var bytes:ByteArray = new ByteArray();
            for (var i:int = 0; i < 120; i++)
                bytes.writeInt(0);
            bytes.position = 0;
            var c:LookRanges = new LookRanges();
            c.opened(new SwfFrames(bytes, 120, 0));
            var clip:SwfClip = new SwfClip(new Sprite(), c);
            clip.show(2);
            trace(c.start, c.end > 2 && c.end <= 10);
            for (i = 3; i <= 30; i++)
                clip.show(i);
            trace(c.end, c.gap, c.largest <= 8);
            clip.show(101);
            trace(c.end);
            c.end = 102;
            for (i = 102; i <= 120; i++)
                clip.show(i);
            trace(c.end, c.gap, c.largest <= 8);
        }
    }

    internal class LookRanges extends SwfCharacter {
        public var start:int = -1;
        public var end:int = 2;
        public var gap:Boolean = false;
        public var largest:int = 0;

        override public function look(from:int, to:int):void {
            if (start < 0)
                start = from;
            if (end != from || to <= from || to > 120)
                gap = true;
            if (largest < to - from)
                largest = to - from;
            end = to;
        }
    }
}
