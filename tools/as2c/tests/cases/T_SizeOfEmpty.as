package
{
	import flash.display.*;
	import flash.media.Video;

	// 2026-12-24: a width or a height given to what has nothing to measure makes both scales 0, and what is drawn into it later
	// stays unseen; a Video has its size. Read from Flash Player 32 (the recording size-of-empty of swf2es, pull request 294).
	public class T_SizeOfEmpty
	{
		private static function show(what:String, o:DisplayObject):void
		{
			trace(what, o.scaleX, o.scaleY, o.width, o.height);
		}

		public static function run():void
		{
			var a:Sprite = new Sprite();
			a.width = 42;
			show("empty", a);
			a.graphics.beginFill(255);
			a.graphics.drawRect(0, 0, 100, 100);
			show("filled later", a);
			var b:Sprite = new Sprite();
			b.scaleX = 2;
			b.addChild(new Sprite());
			b.height = 42;
			show("empty child", b);
			var d:Sprite = new Sprite();
			d.graphics.beginFill(255);
			d.graphics.drawRect(0, 0, 100, 100);
			d.width = 0;
			show("to nothing", d);
			d.width = 42;
			show("and back", d);
			var l:DisplayObject = new Loader();
			l.width = 42;
			show("loader", l);
			var v:DisplayObject = new flash.media.Video(100, 50);
			v.width = 42;
			show("video", v);
		}
	}
}
