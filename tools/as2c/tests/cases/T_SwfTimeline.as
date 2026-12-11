// 2026-12-11: a SWF's sprites, buttons and text fields were not carried over (a stage instance such as
// this.ball.x stopped with a null reference): every level of Microputt is on the timeline. The SWF is
// tests/timeline_case.py; the program of a game gets SwfSymbols from tools/port.py, this test sets the two
// functions itself. The expected lines are Flash Player's rules: a symbol's content is there after super(), its
// instances are the class's properties, a clip loops, labels name frames, addFrameScript runs on entering a frame,
// hitTestPoint with shapeFlag tests the shapes and not the box around them.
package {
    import flash.display.BitmapData;
    import flash.display.DisplayObject;
    import flash.display.MovieClip;
    import flash.display.SimpleButton;
    import flash.display.Sprite;
    import flash.display.SwfClip;
    import flash.display.SwfTimeline;
    import flash.geom.Rectangle;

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

            // frames that hold only their changes (tools/swftimeline): the next frame, a jump, going back, a
            // placement that goes, a mask that stays
            var st:MovieClip = p.steps;
            st.gotoAndStop(1); // it played along with the advances above
            trace(st.totalFrames, st.numChildren, st.getChildAt(0).x);
            st.gotoAndStop(2);
            trace(st.numChildren, st.getChildAt(1).x, st.getChildAt(1).mask == st.getChildAt(0), st.getChildAt(0).mask == null);
            st.gotoAndStop(3);
            trace(st.numChildren, st.getChildAt(1).x);
            st.gotoAndStop(4);
            trace(st.numChildren);
            st.gotoAndStop(3);
            trace(st.numChildren, st.getChildAt(1).x, st.getChildAt(1).mask == st.getChildAt(0));
            st.gotoAndStop(1);
            trace(st.numChildren, st.getChildAt(0).x);
            st.gotoAndStop(4);
            trace(st.numChildren, st.getChildAt(0).x);

            // a mask layer is never drawn, also where it masks nothing (GROW CUBE showed such a layer, a black slab,
            // in its first frame): the clip "gate" has one and nothing above it
            trace(p.gate.numChildren, p.gate.getChildAt(0).isMaskObject());

            // StartSound in a frame: it starts when the frame is entered (the clip's frame 1 already did when it was
            // made, before `base`, so the jump to frame 1 below starts nothing), not by a frame without one; frame 4
            // stops the sound, which is not a start; the way back to frame 1 starts it again
            var v:MovieClip = p.voice;
            var base:int = SwfTimeline.soundsStarted;
            v.gotoAndStop(1);
            trace(SwfTimeline.soundsStarted - base);
            v.gotoAndStop(2);
            trace(SwfTimeline.soundsStarted - base);
            v.gotoAndStop(3);
            trace(SwfTimeline.soundsStarted - base);
            v.gotoAndStop(4);
            trace(SwfTimeline.soundsStarted - base);
            v.gotoAndStop(1);
            trace(SwfTimeline.soundsStarted - base);

            // a clip of nothing but pictures that stays still is drawn as ONE picture (GROW CUBE's cube: 800 pictures
            // walked and drawn every frame, 11 frames a second in Azahar): the STILL-th draw of the same frame makes the
            // picture (draws 0, STILL-2, STILL-1 and STILL+1 are told), the pixels stay the same, another frame is
            // drawn as it is until it stays still too
            var s:MovieClip = p.still;
            var area:BitmapData = new BitmapData(100, 30, true, 0);
            var was:int = SwfClip.bakes;
            s.gotoAndStop(1);
            var first:Number = 0;
            for (var n:int = 0; n <= SwfClip.STILL + 1; n++) {
                var text:String = shot(s, area);
                if (n == 0)
                    first = sum(area);
                if (n == 0 || n >= SwfClip.STILL - 2 && n != SwfClip.STILL)
                    trace(text, SwfClip.bakes - was, sum(area) == first);
            }
            s.gotoAndStop(2);
            for (n = 0; n <= SwfClip.STILL + 1; n++) {
                text = shot(s, area);
                if (n == 0)
                    first = sum(area);
                if (n == 0 || n >= SwfClip.STILL - 2 && n != SwfClip.STILL)
                    trace(text, SwfClip.bakes - was, sum(area) == first);
            }
            // another child at the end (the game adds and takes people and effects all the time): the pictures of the
            // runs before it stay, no picture is made again
            s.addChild(new MovieClip());
            for (n = 0; n <= SwfClip.STILL + 1; n++)
                text = shot(s, area);
            trace(text, SwfClip.bakes - was, sum(area) == first);
        }

        // the alpha of three points of the bitmap after the clip is drawn into it
        private static function shot(c:MovieClip, bd:BitmapData):String {
            bd.fillRect(new Rectangle(0, 0, 100, 30), 0);
            bd.draw(c);
            return (bd.getPixel32(5, 5) >>> 24) + " " + (bd.getPixel32(35, 5) >>> 24) + " " + (bd.getPixel32(65, 5) >>> 24);
        }

        private static function sum(bd:BitmapData):Number {
            var t:Number = 0;
            for (var y:int = 0; y < 30; y++)
                for (var x:int = 0; x < 100; x++)
                    t += bd.getPixel32(x, y);
            return t;
        }
    }
}
