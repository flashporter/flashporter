// the symbol class of cases/T_SwfTimeline's placed child (character 14 of timeline_case.py): its constructor
// asks for its parent, which Flash has attached before the constructor body runs (SwfClip.place/SwfTimeline.create)
package {
    import flash.display.MovieClip;

    public class SwfParentCase extends MovieClip {
        // made before super(): it must not take the parent that waits for this object (Battle Panic's Main)
        private var made:flash.display.DisplayObject = flash.display.SwfTimeline.create(12);
        public static var seen:String = "not made";
        public static var seenAt:String = "not made";

        // its own rotation, kept in an object its constructor makes (Demons vs Fairyland's VectorClip): the place given before
        // the constructor must not go through it
        private var kept:flash.geom.Point;
        override public function set rotation(v:Number):void {
            kept.x = v;
            super.rotation = v;
        }

        public function SwfParentCase() {
            super();
            kept = new flash.geom.Point(super.rotation, 0);
            seen = (parent is SwfPanelCase ? "panel" : "none") + ":" + (loaderInfo != null);
            // and its place: Demons vs Fairyland's tiles and buttons keep x and y from here (2027-01-01)
            seenAt = x + "," + y + "," + scaleX;
        }
    }
}
