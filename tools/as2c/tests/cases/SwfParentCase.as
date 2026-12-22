// the symbol class of cases/T_SwfTimeline's placed child (character 14 of timeline_case.py): its constructor
// asks for its parent, which Flash has attached before the constructor body runs (SwfClip.place/SwfTimeline.create)
package {
    import flash.display.MovieClip;

    public class SwfParentCase extends MovieClip {
        // made before super(): it must not take the parent that waits for this object (Battle Panic's Main)
        private var made:flash.display.DisplayObject = flash.display.SwfTimeline.create(12);
        public static var seen:String = "not made";

        public function SwfParentCase() {
            super();
            seen = (parent is SwfPanelCase ? "panel" : "none") + ":" + (loaderInfo != null);
        }
    }
}
