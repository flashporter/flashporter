// the symbol class of cases/T_SwfTimeline (character 4 of tests/timeline_case.py)
package {
    import flash.display.MovieClip;
    import flash.display.SimpleButton;
    import flash.text.TextField;

    public dynamic class SwfPanelCase extends MovieClip {
        public var ball:MovieClip;
        public var steps:MovieClip;
        public var gate:MovieClip;
        public var voice:MovieClip;
        public var still:MovieClip;
        public var go_btn:SimpleButton;
        public var label_txt:TextField;
        public var parent_case:SwfParentCase;
        public var ownField:int = 3;
        public var childrenInCtor:int;

        public function SwfPanelCase() {
            super();
            childrenInCtor = numChildren;
        }
    }
}
