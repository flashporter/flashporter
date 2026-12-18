// the symbol class of cases/T_SwfTimelineMovie (character 4 of tests/timeline_case.py child_movie)
package {
    import flash.display.MovieClip;
    import flash.text.TextField;

    public dynamic class SwfMovieCase extends MovieClip {
        public var ball:MovieClip;
        public var label_txt:TextField;
        public var childrenInCtor:int;

        public function SwfMovieCase() {
            super();
            childrenInCtor = numChildren;
        }
    }
}
