// The scenes of a main timeline (2026-12-23): MovieClip.scenes had one scene for every clip, gotoAndPlay and gotoAndStop did not
// look at their scene, nextScene and prevScene were not there. The rules are the ActionScript reference's (MovieClip): a frame
// number and currentFrame count from the scene's first frame, totalFrames counts all scenes. The SWF is tests/timeline_case.py's:
// scene "Intro" of one frame, scene "Game" of two, the second of them labelled "boss".
package {
	import flash.display.DisplayObject;
	import flash.display.MovieClip;
	import flash.display.Scene;
	import flash.display.Sprite;
	import flash.display.SwfTimeline;

	public class T_Scenes {
		private static function at(mc:MovieClip):String {
			return mc.currentScene.name + " " + mc.currentFrame + " " + mc.currentLabel + " " + mc.isPlaying;
		}

		public static function run():void {
			SwfTimeline.symbolId = function(o:Object):int { return o is SwfPanelCase ? 4 : o is SwfParentCase ? 14 : -1; };
			SwfTimeline.symbolCreate = function(id:int):DisplayObject {
				return id == 4 ? new SwfPanelCase() : id == 14 ? new SwfParentCase() : null;
			};
			SwfTimeline.symbolClass = function(id:int):Class { return id == 4 ? SwfPanelCase : id == 14 ? SwfParentCase : null; };
			Sprite.swfAttach = SwfTimeline.attach;
			var root:MovieClip = SwfTimeline.create(0) as MovieClip;
			var list:Array = root.scenes;
			for each (var s:Scene in list) {
				trace(s.name, s.numFrames, s.labels.length, s.labels.length > 0 ? s.labels[0].name + " " + s.labels[0].frame : "-");
			}
			trace(root.totalFrames, at(root));
			root.gotoAndStop(2, "Game");
			trace(at(root), root.currentFrameLabel, root.currentLabels.length);
			root.gotoAndStop(1);
			trace("frame 1 of this scene:", at(root));
			root.prevScene();
			trace("prevScene:", at(root));
			root.prevScene();
			trace("no scene before it:", at(root));
			root.gotoAndPlay("boss");
			trace("a label of another scene:", at(root));
			root.gotoAndPlay(1, "Intro");
			root.nextScene();
			trace("nextScene:", at(root));
			root.nextScene();
			trace("no scene after it:", at(root));
			try {
				root.gotoAndStop(1, "Outro");
			} catch (e:ArgumentError) {
				trace(e.errorID, at(root));
			}
			// sent by its own frame script it goes when the script is over (T_FrameScriptGoto), to the scene named
			root.addFrameScript(2, function():void {
				root.prevScene();
				trace("in the script:", at(root));
			}, 0, function():void {
				root.gotoAndPlay(1, "Game");
				root.stop();
				trace("in the next one:", at(root));
			});
			root.gotoAndStop("boss");
			MovieClip.runFrameScripts();
			trace("after them:", at(root));
			var made:MovieClip = new MovieClip();
			trace(made.scenes.length, made.currentScene.numFrames, made.currentFrame, made.currentLabels.length);
			// (0: a clip that code makes is on no frame, T_NewClipFrame)
			made.nextScene();
			trace(made.currentFrame);
		}
	}
}
