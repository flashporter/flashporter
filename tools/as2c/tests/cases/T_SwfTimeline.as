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
    import flash.display.Stage;
    import flash.display.SwfCharacter;
    import flash.display.SwfClip;
    import flash.display.SwfPlace;
    import flash.display.SwfTimeline;
    import flash.display.SwfVideo;
    import flash.geom.Rectangle;

    public class T_SwfTimeline {
        public static function run():void {
            SwfTimeline.symbolId = function(o:Object):int { return o is SwfPanelCase ? 4 : o is SwfParentCase ? 14 : -1; };
            SwfTimeline.symbolCreate = function(id:int):DisplayObject {
                return id == 4 ? new SwfPanelCase() : id == 14 ? new SwfParentCase() : null;
            };
            SwfTimeline.symbolClass = function(id:int):Class { return id == 4 ? SwfPanelCase : id == 14 ? SwfParentCase : null; };
            Sprite.swfAttach = SwfTimeline.attach;

            var p:SwfPanelCase = new SwfPanelCase();
            // on a stage: a clip off it waits while an incremental collection has not reached it (MovieClip.advanceAll), and
            // the frame it is on below would hang on where the collector is
            var stage:Stage = new Stage();
            stage.addChild(p);
            trace(p.childrenInCtor, p.numChildren, p.ownField);
            // 2026-12-19: a symbol clip's Scene labels (Shopping Cart Hero 3's MovieClipInstance.PlayLoop
            // reads currentScene.labels)
            trace(p.ball.currentScene.labels.length, p.ball.currentScene.labels[0].name,
                p.ball.currentScene.labels[0].frame, p.ball.currentScene.numFrames);
            // 2026-12-19: a timeline-placed symbol's constructor sees its parent (Hack Slash Crawl's loadbar:
            // MovieClip(parent).loaderInfo in its constructor); the child is at its depth after the placement.
            // (its loaderInfo is null here: p is not on the stage yet, T_LoaderInfoOffStage)
            trace(SwfParentCase.seen, p.parent_case == p.getChildAt(7), p.parent_case is SwfParentCase,
                p.parent_case.parent == p);
            trace("at", SwfParentCase.seenAt == p.parent_case.x + "," + p.parent_case.y + "," + p.parent_case.scaleX, SwfParentCase.seenAt != "0,0,1");
            trace(p.ball.x, p.ball.y, p.ball.name, p.ball.parent == p, p.getChildByName("go_btn") == p.go_btn);
            var ball:MovieClip = p.ball;
            trace(ball.currentFrame, ball.totalFrames, ball.currentLabel, ball.getChildAt(0).x);
            var names:Array = [];
            for each (var label:FrameLabel in ball.currentLabels)
                names.push(label.name + label.frame);
            trace("labels", names, new MovieClip().currentLabels.length);
            ball.gotoAndStop(2);
            trace(ball.currentFrame, ball.currentLabel, ball.getChildAt(0).x);
            ball.gotoAndStop("first");
            trace(ball.currentFrame, ball.numChildren, ball.getChildAt(0).x);
            trace(p.hitTestPoint(105, 45, true), p.hitTestPoint(99, 45, true), p.hitTestPoint(150, 80, true));
            trace(p.hitTestPoint(150, 80));

            var b:SimpleButton = p.go_btn;
            trace(b.x, b.upState != null, (b.overState as Sprite).getChildAt(0).x, (b.downState as Sprite).getChildAt(0).x);
            trace(p.label_txt.text, p.label_txt.x, p.label_txt.y, p.label_txt.width);
            // 2026-12-23: a button with a class of its own, made by the code (Shopping Cart Hero 3's shop: new store_but_PCash())
            var plainId:Function = SwfTimeline.symbolId;
            SwfTimeline.symbolId = function(o:Object):int { return o is SwfButtonCase ? 3 : -1; };
            var own:SwfButtonCase = new SwfButtonCase();
            trace(own.stateInCtor, own.overState != null && (own.overState as Sprite).getChildAt(0).x == (b.overState as Sprite).getChildAt(0).x,
                own.hitTestState != null, new SimpleButton().upState);
            SwfTimeline.symbolId = plainId;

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

            // an animation that holds its frames for a few draws only: its pictures change too soon to pay, and after three
            // of them it must stand still for longer (a new picture is a new upload)
            was = SwfClip.bakes;
            for (var turn:int = 0; turn < 8; turn++) {
                s.gotoAndStop(1 + turn % 2);
                for (n = 0; n <= SwfClip.STILL; n++) {
                    DisplayObject.layersBegin();
                    shot(s, area);
                }
            }
            trace("held frames", SwfClip.bakes - was);
            // two small things far apart are no picture: it would be nearly all empty
            for (n = 0; n < 40; n++) {
                DisplayObject.layersBegin();
                shot(s, area);
            }
            was = SwfClip.bakes;
            s.getChildAt(1).x += 900;
            for (n = 0; n < 40; n++) {
                DisplayObject.layersBegin();
                shot(s, area);
            }
            trace("far apart", SwfClip.bakes - was);
            s.getChildAt(1).x -= 900;

            // a masked child that stays still is put together once, then its kept picture is drawn (GROW CUBE's late game:
            // 13 ms a frame in Azahar for things that did not move); moved, or its mask moved, it is made again
            st.gotoAndStop(2);
            st.getChildAt(1).x = 10; // half under the mask
            var masked:BitmapData = new BitmapData(100, 30, true, 0);
            var clips:int = DisplayObject.clipsDrawn;
            for (n = 0; n < 5; n++) {
                DisplayObject.layersBegin();
                shot(st, masked);
                if (n == 0)
                    first = sum(masked);
                trace("masked", DisplayObject.clipsDrawn - clips, sum(masked) == first, first > 0);
            }
            st.getChildAt(0).x += 3;
            clips = DisplayObject.clipsDrawn;
            for (n = 0; n < 4; n++) {
                DisplayObject.layersBegin();
                shot(st, masked);
                if (n == 0)
                    var second:Number = sum(masked);
                trace("mask moved", DisplayObject.clipsDrawn - clips, sum(masked) == second, second != first);
            }

            // other sizes one after the other: nothing of the larger picture is left in a smaller one
            var sizes:Array = [];
            for each (var at:int in [10, 2, 18, 10, 18, 2]) {
                st.getChildAt(1).x = at;
                DisplayObject.layersBegin();
                shot(st, masked);
                sizes.push(sum(masked));
            }
            trace("other sizes", sizes[0] == sizes[3], sizes[1] == sizes[5], sizes[2] == sizes[4], sizes[0] != sizes[1], sizes[1] != sizes[2]);
            st.getChildAt(1).x = 10;

            // a thing the timeline takes and puts back is the same object, as it was when it was new (GROW CUBE made 260 a
            // frame); one the program listens to is the program's: Flash's new object comes
            var off:DisplayObject = st.getChildAt(1);
            off.alpha = 0.5;
            var back:int = SwfClip.cameBack;
            st.gotoAndStop(4);
            trace("taken", st.numChildren, off.parent == null);
            st.gotoAndStop(2);
            trace("came back", st.getChildAt(1) == off, off.alpha, off.x, SwfClip.cameBack - back);
            off.addEventListener("enterFrame", function(e:*):void { });
            st.gotoAndStop(4);
            st.gotoAndStop(2);
            trace("not this one", st.getChildAt(1) == off, st.getChildAt(1).x, SwfClip.cameBack - back);

            // 2026-12-18: the picture of a still clip is the clip as it is drawn without one, also when its leftmost child
            // stands between two pixels (Microputt: the picture of a hole began at x -186.85; its background, at x 0, was
            // drawn into it smoothed at 187.85, 60 ms in Azahar at the end of every hole, and blurred twice)
            s.gotoAndStop(1);
            // (120 draws: a run looked at in vain waits BACK_OFF draws, one that changed often stands still STILL * 8)
            s.getChildAt(7).x = -10.4;
            was = SwfClip.bakes;
            for (n = 0; n < 120; n++) {
                DisplayObject.layersBegin();
                text = shot(s, area);
                if (n == 0)
                    first = sum(area);
            }
            trace("between pixels", SwfClip.bakes - was, sum(area) == first, text);
            // 2026-12-18: with the 3D picture on and depths given by the game's port (Microputt's course, ball and flags), no
            // picture is made of still children: it would have one depth for all of them
            s.getChildAt(7).x = -20.4;
            was = SwfClip.bakes;
            DisplayObject.bakeOff = true;
            for (n = 0; n < 120; n++) {
                DisplayObject.layersBegin();
                text = shot(s, area);
            }
            DisplayObject.bakeOff = false;
            trace("in 3D", SwfClip.bakes - was, text);

            // an error in a frame script ends that script only: the next one runs, and the program goes on
            s.gotoAndStop(3);
            s.addFrameScript(0, function():void { trace("script 1"); var none:MovieClip = null; none.play(); trace("not here"); },
                1, function():void { trace("script 2"); });
            s.gotoAndStop(1);
            s.gotoAndStop(2);
            MovieClip.runFrameScripts();
            trace("after the scripts");

            // a clip just made: its first frame's script runs before it moves on, with that frame's objects (ImmorTall's
            // preloader listens to a button of frame 1 and stops there)
            var youngPanel:SwfPanelCase = new SwfPanelCase();
            stage.addChild(youngPanel);
            var young:MovieClip = youngPanel.ball;
            young.addFrameScript(0, function():void { trace("script of frame 1 on", young.currentFrame); young.stop(); });
            MovieClip.advanceAll();
            MovieClip.runFrameScripts();
            MovieClip.advanceAll();
            trace(young.currentFrame, young.isPlaying);
            // 2026-12-23: a frame of an embedded video has no character of its own; asking it stopped Hack Slash Crawl
            // and Bite Jacker at their first frames
            var film:MovieClip = SwfTimeline.create(17) as MovieClip;
            trace(film.numChildren, film.getChildAt(0) is SwfVideo);
            film.gotoAndStop(2);
            trace(film.currentFrame, film.numChildren, film.getChildAt(0) is SwfVideo);
            // 2026-12-24: memory is short: the frames of timelines nobody plays go, and come back when they are asked for
            // (Battle Panic held 30000 placements of clips it had turned into pictures)
            var again:MovieClip = youngPanel.ball;
            again.gotoAndStop(1);
            // 2026-12-24: a timeline's frames stay bytes, and playing them makes no objects (30000 records in Battle Panic)
            st.gotoAndStop(1);
            for (n = 0; n < 3; n++)
                for (var g:int = 1; g <= st.totalFrames; g++)
                    st.gotoAndStop(g);
            was = SwfPlace.made;
            for (n = 0; n < 20; n++)
                for (g = 1; g <= st.totalFrames; g++)
                    st.gotoAndStop(g);
            trace("records", SwfPlace.made - was < 20, SwfPlace.made < 200);

            var here:int = SwfCharacter.openTimelines;
            DisplayObject.layerFrame += 2;
            SwfCharacter.urgent();
            trace("timelines", here > 0, SwfCharacter.openTimelines);
            var x1:Number = again.getChildAt(0).x;
            again.gotoAndStop(2);
            trace(again.currentFrame, again.currentLabel, x1, again.getChildAt(0).x, SwfCharacter.openTimelines);
            DisplayObject.layerFrame += 2;
            SwfCharacter.urgent();
            again.gotoAndStop("first");
            trace(again.currentFrame, again.numChildren, again.getChildAt(0).x);

            // 2026-12-24: each frame of a morph is a picture of its own here, and a clip kept an object of every one that its frames
            // took: Immortall's 1900 smoke clips had 21000 of them, 13 MB of a console's 64. One waits for the depth and
            // becomes the next picture (Flash's morph is one object); its size and its pointer test are the new picture's
            var turn:MovieClip = SwfTimeline.create(20) as MovieClip;
            stage.addChild(turn);
            var one:DisplayObject = turn.getChildAt(0);
            var seen:Array = [];
            var others:int = 0;
            for (n = 0; n < 9; n++) {
                turn.gotoAndStop(n % 3 + 1);
                var now:DisplayObject = turn.getChildAt(0);
                if (now != one)
                    others++;
                seen.push(now.width + "x" + now.height + (turn.hitTestPoint(25, 2, true) ? "*" : ""));
            }
            trace("one object", others, turn.numChildren);
            trace(seen.join(" "));
            // a mask that is an upright rectangle by its shape is one, whatever its picture's corners are: The Prowlies' frame, made
            // 2.3 times as large for the camera, had the round corners of its line. Cut by layers: 1.2 s a frame (Azahar, 2026-12-25)
            trace("box", SwfTimeline.character(34).solidRect());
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
