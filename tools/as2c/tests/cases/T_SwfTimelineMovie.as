// 2026-12-18: a SWF the game loads (port.json "translated": {"movies"}, Loader.load) was translated, but its
// sprites, shapes and text fields were not there: SwfTimeline read only the game's own _swf/timeline.bin, and a
// loaded SWF's character ids are the same numbers as the game's. Now each loaded SWF has its own folder and its ids
// a part of their own (SwfTimeline.MOVIE * its number); tools/port.py writes the call to addMovie into the wrapper
// class, this test makes it itself. The SWF is tests/timeline_case.py child_movie, which uses the game's ids with
// other content. The expected lines are what that SWF holds (Flash Player shows the loaded SWF's own symbols).
package {
    import flash.display.DisplayObject;
    import flash.display.MovieClip;
    import flash.display.SwfTimeline;

    public class T_SwfTimelineMovie {
        public static function run():void {
            var own:int = SwfTimeline.MOVIE + 4;
            SwfTimeline.addMovie(1, "_swf/movies/case/",
                function(o:Object):int { return o is SwfMovieCase ? own : -1; },
                function(id:int):DisplayObject { return id == own ? new SwfMovieCase() : null; });

            var m:SwfMovieCase = new SwfMovieCase();
            trace(m.childrenInCtor, m.numChildren);
            trace(m.ball.x, m.ball.y, m.ball.name, m.ball.totalFrames, m.ball.currentLabel);
            trace(m.ball.getChildAt(0).width, m.ball.getChildAt(0).height);
            m.ball.gotoAndStop("shut");
            trace(m.ball.currentFrame, m.ball.getChildAt(0).x);
            trace(m.label_txt.text, m.label_txt.y);

            // a character made by id: the loaded SWF's sprite 2, not the game's
            var made:MovieClip = SwfTimeline.create(SwfTimeline.MOVIE + 2) as MovieClip;
            trace(made.totalFrames, made.currentLabel, made.getChildAt(0).width);

            // the game's own SWF keeps its ids and its folder
            trace(SwfTimeline.character(2).id, SwfTimeline.character(SwfTimeline.MOVIE + 2).id);
            trace(SwfTimeline.folderOf(9), SwfTimeline.folderOf(SwfTimeline.MOVIE + 9));
            // a movie that was not added has no characters; adding movie 1 again changes nothing
            trace(SwfTimeline.character(2 * SwfTimeline.MOVIE + 2) == null);
            SwfTimeline.addMovie(1, "_swf/elsewhere/", null, null);
            trace(SwfTimeline.folderOf(SwfTimeline.MOVIE + 1));
        }
    }
}
