// The streamed sound of a timeline (SoundStreamBlock tags: the music and voices of a film made in Flash's editor). It plays while the
// clip plays: it ends when the clip stops, jumps or leaves the stage, and goes on from the frame's own place in the sound when the clip
// plays on from there.
// ADAPTATION: Flash lets the sound lead and leaves pictures out when they come too late. Here every frame is shown: where the program is
// slower than its frame rate, the sound runs ahead of the pictures until the clip stops or jumps.
package flash.display
{
	import flash.events.Event;
	import flash.media.SoundChannel;

	public class SwfStream
	{
		private var _clip:MovieClip;
		private var _id:int;
		private var _from:int; // the frame it begins on
		private var _on:Boolean = false; // begun for the frames since the last stop or jump (it may have come to its end)
		private var _channel:SoundChannel;

		public function SwfStream(clip:MovieClip, id:int, from:int)
		{
			_clip = clip;
			_id = id;
			_from = from;
			clip.setSwfStream(this);
			clip.addEventListener(Event.REMOVED_FROM_STAGE, removed);
		}

		// the clip shows another frame; next: the one after the frame it was on
		public function entered(frame:int, next:Boolean):void
		{
			if (!next || !_clip.isPlaying)
				halt();
			if (_on || frame < _from || !_clip.isPlaying || _clip.nativeStage() == null)
				return;
			_on = true;
			// (a clip is made before it is on the stage: its first frame's sound begins with the second)
			var late:int = frame - _from;
			_channel = SwfTimeline.startStream(_id, late <= 1 ? 0 : late * 1000 / _clip.nativeStage().frameRate);
		}

		public function halt():void
		{
			_on = false;
			if (_channel != null)
				_channel.stop();
			_channel = null;
		}

		private function removed(e:Event):void { halt(); }
	}
}
