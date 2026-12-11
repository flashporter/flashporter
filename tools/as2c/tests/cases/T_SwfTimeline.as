// 2026-12-11: a SWF's sprites, buttons and text fields were not carried over (a stage instance such as
// this.ball.x stopped with a null reference): every level of Microputt is on the timeline. The SWF is
// tests/timeline_case.py; the program of a game gets SwfSymbols from tools/port.py, this test sets the two
// functions itself. The expected lines are Flash Player's rules: a symbol's content is there after super(), its
// instances are the class's properties, a clip loops, labels name frames, addFrameScript runs on entering a frame,
// hitTestPoint with shapeFlag tests the shapes and not the box around them.
package {
    import flash.display.DisplayObject;
    import flash.display.MovieClip;
    import flash.display.SimpleButton;
    import flash.display.Sprite;
    import flash.display.SwfTimeline;

    public class T_SwfTimeline {
        public static function run():void {
            SwfTimeline.symbolId = function(o:Object):int { return o is SwfPanelCase ? 4 : -1; };
            SwfTimeline.symbolCreate = function(id:int):DisplayObject { return id == 4 ? new SwfPanelCase() : null; };
            Sprite.swfAttach = SwfTimeline.attach;

            var p:SwfPanelCase = new SwfPanelCase();
            trace(p.childrenInCtor, p.numChildren, p.ownField);
            trace(p.ball.x, p.ball.y, p.ball.name, p.ball.parent == p, p.getChildByName("go_btn") == p.go_btn);
            var ball:MovieClip = p.ball;
            trace(ball.currentFrame, ball.totalFrames, ball.currentLabel, ball.getChildAt(0).x);
            ball.gotoAndStop(2);
            trace(ball.currentFrame, ball.currentLabel, ball.getChildAt(0).x);
            ball.gotoAndStop("first");
            trace(ball.currentFrame, ball.numChildren, ball.getChildAt(0).x);
            trace(p.hitTestPoint(105, 45, true), p.hitTestPoint(99, 45, true), p.hitTestPoint(150, 80, true));
            trace(p.hitTestPoint(150, 80));

            var b:SimpleButton = p.go_btn;
            trace(b.x, b.upState != null, (b.overState as Sprite).getChildAt(0).x, (b.downState as Sprite).getChildAt(0).x);
            trace(p.label_txt.text, p.label_txt.x, p.label_txt.y, p.label_txt.width);

            ball.play();
            MovieClip.advanceAll();
            trace(ball.currentFrame);
            MovieClip.advanceAll();
            trace(ball.currentFrame);
            ball.addFrameScript(1, function():void { trace("script of frame 2"); ball.stop(); });
            MovieClip.advanceAll();
            MovieClip.runFrameScripts();
            MovieClip.advanceAll();
            trace(ball.currentFrame, ball.isPlaying);
        }
    }
}
