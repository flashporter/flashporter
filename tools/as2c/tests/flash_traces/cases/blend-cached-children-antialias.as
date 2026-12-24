package
{
	import flash.display.*;
	import flash.events.Event;

	// Blends inside clips cached as bitmaps: Flash blends a child onto the
	// clip's bitmap, not onto what is below the clip. Each cell over black,
	// white and a colour: a sibling on the left, a child square in a mode over
	// the middle. The last row changes on the second frame: a child already in
	// a cached clip takes a blend mode or gives it up, a blended child is
	// removed or added, a clip is cached or no longer.
	public class BlendCachedChildren extends Sprite
	{
		private var changes:Array = [];

		private function rect(g:Graphics, color:uint, alpha:Number, x:Number, y:Number, w:Number, h:Number):void
		{
			g.beginFill(color, alpha);
			g.drawRect(x, y, w, h);
			g.endFill();
		}

		public function BlendCachedChildren()
		{
			// The child's mode, alpha, the sibling's alpha (0 for none), the clip's mode, whether it
			// is cached, and the kind: plain, deep (the child in a sprite within the clip), or
			// nested (the cached clip in a clip in layer mode).
			var probes:Array = [
					["invert", 1, 1, "normal", true, "plain"],
					["invert", 0.5, 0.5, "normal", true, "plain"],
					["invert", 1, 0, "normal", true, "plain"],
					["subtract", 1, 1, "normal", true, "plain"],
					["subtract", 0.5, 0.5, "normal", true, "plain"],
					["difference", 1, 1, "normal", true, "plain"],
					["erase", 1, 1, "normal", true, "plain"],
					["alpha", 0.5, 1, "normal", true, "plain"],
					["multiply", 1, 1, "normal", true, "plain"],
					["add", 1, 1, "normal", true, "plain"],
					["screen", 1, 1, "normal", true, "plain"],
					["hardlight", 0.5, 0.5, "normal", true, "plain"],
					["lighten", 1, 1, "normal", true, "plain"],
					["overlay", 1, 1, "normal", true, "plain"],
					["invert", 1, 1, "normal", true, "deep"],
					["subtract", 1, 1, "normal", true, "deep"],
					["invert", 1, 1, "multiply", true, "plain"],
					["invert", 1, 1, "invert", true, "plain"],
					["subtract", 1, 1, "layer", true, "plain"],
					["invert", 1, 1, "normal", false, "plain"],
					["subtract", 1, 1, "normal", false, "plain"],
					["invert", 1, 1, "normal", true, "nested"],
					["subtract", 1, 1, "normal", true, "nested"],
					["erase", 1, 1, "normal", true, "nested"],
					["invert", 1, 1, "layer", true, "deep"],
					["darken", 1, 1, "normal", true, "plain"],
					["invert", 0.5, 1, "normal", true, "faded"],
					["subtract", 1, 0.5, "normal", true, "faded"],
				];
			// Each changed on the second frame: the child's mode before and after ("" removes it,
			// "+" leaves it and adds an erased child), and whether the clip is cached before and
			// after; deep puts the child in a sprite within the clip.
			var changing:Array = [
					["normal", "invert", true, true, false],
					["invert", "", true, true, false],
					["invert", "normal", true, true, false],
					["normal", "subtract", true, true, true],
					["invert", "invert", false, true, false],
					["invert", "invert", true, false, false],
					["normal", "+", true, true, false],
				];
			var grounds:Array = [0x000000, 0xffffff, 0xe05030];
			var top:Number = int((probes.length + 6) / 7) * grounds.length * 40;
			for (var c:int = 0; c < changing.length; c++)
			{
				var change:Array = changing[c];
				for (var cg:int = 0; cg < grounds.length; cg++)
				{
					var cx:Number = c * 40;
					var cy:Number = top + cg * 40;
					rect(graphics, grounds[cg], 1, cx, cy, 40, 40);
					var cached:Sprite = new Sprite();
					cached.cacheAsBitmap = change[2];
					cached.x = cx;
					cached.y = cy;
					addChild(cached);
					rect(cached.graphics, 0x336699, 1, 4, 4, 16, 32);
					var within:Sprite = cached;
					if (change[4])
					{
						within = new Sprite();
						cached.addChild(within);
					}
					var child:Shape = new Shape();
					rect(child.graphics, 0x2848a0, 1, 10, 8, 24, 24);
					child.blendMode = change[0];
					within.addChild(child);
					changes.push([change, cached, within, child]);
				}
			}
			addEventListener(Event.ENTER_FRAME, changeOnce);
			for (var g:int = 0; g < grounds.length; g++)
			{
				for (var p:int = 0; p < probes.length; p++)
				{
					var x:Number = (p % 7) * 40;
					var y:Number = (int(p / 7) * grounds.length + g) * 40;
					rect(graphics, grounds[g], 1, x, y, 40, 40);
					var probe:Array = probes[p];
					var parent:DisplayObjectContainer = this;
					if (probe[5] == "nested")
					{
						var outer:Sprite = new Sprite();
						outer.blendMode = "layer";
						addChild(outer);
						parent = outer;
					}
					var clip:Sprite = new Sprite();
					clip.blendMode = probe[3];
					clip.cacheAsBitmap = probe[4];
					clip.x = x;
					clip.y = y;
					if (probe[5] == "faded")
					{
						clip.alpha = 0.6;
					}
					parent.addChild(clip);
					if (probe[2] > 0)
					{
						rect(clip.graphics, 0x336699, probe[2], 4, 4, 16, 32);
					}
					var holder:Sprite = clip;
					if (probe[5] == "deep")
					{
						holder = new Sprite();
						clip.addChild(holder);
					}
					var s:Shape = new Shape();
					rect(s.graphics, 0x2848a0, probe[1], 10, 8, 24, 24);
					s.blendMode = probe[0];
					holder.addChild(s);
				}
			}
			trace("drawn");
		}

		private function changeOnce(e:Event):void
		{
			removeEventListener(Event.ENTER_FRAME, changeOnce);
			for (var i:int = 0; i < changes.length; i++)
			{
				var change:Array = changes[i][0];
				var cached:Sprite = changes[i][1];
				var within:Sprite = changes[i][2];
				var child:Shape = changes[i][3];
				if (change[1] == "")
				{
					within.removeChild(child);
				}
				else if (change[1] == "+")
				{
					var added:Shape = new Shape();
					rect(added.graphics, 0, 1, 2, 20, 36, 8);
					added.blendMode = "erase";
					within.addChild(added);
				}
				else
				{
					child.blendMode = change[1];
				}
				cached.cacheAsBitmap = change[3];
			}
			trace("changed");
		}
	}
}
