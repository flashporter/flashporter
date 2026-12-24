// 2026-12-24: the streamed sound of a timeline (SoundStreamBlock) was written into an AS3 game's files and never played: a film's music and
// voices were missing (the AVM1 player plays them). The SWF is tests/timeline_case.py: 40 frames, the sound from frame 2 on. The expected
// lines follow the Flash documentation (a streamed sound goes with its timeline); not run in Flash Player.
package {
	import flash.display.MovieClip;
	import flash.display.Stage;
	import flash.display.SwfTimeline;

	public class T_SwfStream {
		private static var was:int;
		private static function told(name:String, m:MovieClip):void {
			trace(name, m.currentFrame, SwfTimeline.streamsStarted - was, SwfTimeline.streamsStarted > was ? Math.round(SwfTimeline.streamedFrom) : "-");
			was = SwfTimeline.streamsStarted;
		}

		public static function run():void {
			was = SwfTimeline.streamsStarted;
			var stage:Stage = new Stage(200, 100);
			stage.frameRate = 25;
			var m:MovieClip = SwfTimeline.create(33) as MovieClip;
			told("made", m);
			stage.addChild(m);
			MovieClip.advanceAll();
			told("frame 2", m);
			MovieClip.advanceAll();
			told("plays on", m);
			m.stop();
			m.gotoAndStop(10);
			told("stopped at", m);
			m.nextFrame();
			told("nextFrame", m);
			m.play();
			MovieClip.advanceAll();
			told("play from there", m);
			m.gotoAndPlay(27);
			told("jump", m);
			stage.removeChild(m);
			stage.addChild(m);
			MovieClip.advanceAll();
			told("back on the stage", m);
			m.gotoAndPlay(1);
			told("before it", m);
			MovieClip.advanceAll();
			told("its beginning", m);
			m.gotoAndPlay(40);
			told("last frame", m);
			MovieClip.advanceAll();
			told("round", m);
			MovieClip.advanceAll();
			told("again", m);
		}
	}
}
