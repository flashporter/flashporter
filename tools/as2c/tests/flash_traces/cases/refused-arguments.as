// Arguments the player's API refuses or takes in a way of its own, traced as
// Flash's: null where an object, a name or a listener is asked for, an odd
// addFrameScript, which registers nothing, children that would hold
// themselves or the stage, an index looked at before the child, a mask of
// oneself, a request without a URL, and the values of Stage.quality and
// TextFormat.color. Each line is what came of it: the value read back, or
// the error's class and number.
package
{
	import flash.display.*;
	import flash.events.*;
	import flash.geom.*;
	import flash.media.Sound;
	import flash.net.*;
	import flash.system.ApplicationDomain;
	import flash.text.*;
	import flash.utils.getDefinitionByName;

	public class RefusedArguments extends MovieClip
	{
		private var _o:Sprite = new Sprite();
		private var _kid:Sprite = new Sprite();

		public function RefusedArguments()
		{
			super();
			_o.name = "o";
			_kid.name = "kid";
			_o.addChild(_kid);
			if (stage)
			{
				run();
			}
			else
			{
				addEventListener(Event.ADDED_TO_STAGE, run);
			}
		}

		private function of(what:String, f:Function):void
		{
			try
			{
				trace(what + ":", f());
			}
			catch (e:Error)
			{
				trace(what + ":", e.name, e.errorID);
			}
		}

		private function never():void
		{
			trace("a frame script ran");
		}

		private function run(e:Event = null):void
		{
			removeEventListener(Event.ADDED_TO_STAGE, run);
			children();
			objects();
			loads();
			names();
			text();
			quality();
		}

		private function children():void
		{
			of("add itself", function():*
			{
				return _o.addChild(_o);
			});
			of("add itself past the end", function():*
			{
				return _o.addChildAt(_o, 9);
			});
			of("add its parent", function():*
			{
				return _kid.addChild(_o);
			});
			of("add its parent past the end", function():*
			{
				return _kid.addChildAt(_o, 9);
			});
			of("add the stage", function():*
			{
				return _o.addChild(stage);
			});
			of("add the stage past the end", function():*
			{
				return _o.addChildAt(stage, 9);
			});
			of("add the stage to itself", function():*
			{
				return stage.addChild(stage);
			});
			of("add null past the end", function():*
			{
				return _o.addChildAt(null, 9);
			});
			of("contains null", function():*
			{
				return _o.contains(null);
			});
			of("contains itself", function():*
			{
				return _o.contains(_o);
			});
			of("index of another", function():*
			{
				_o.setChildIndex(new Sprite(), 0);
				return "ok";
			});
			of("index past the end of another", function():*
			{
				_o.setChildIndex(new Sprite(), 1);
				return "ok";
			});
			of("index of null past the end", function():*
			{
				_o.setChildIndex(null, 9);
				return "ok";
			});
		}

		private function objects():void
		{
			of("mask itself", function():*
			{
				_o.mask = _o;
				return _o.mask;
			});
			of("mask itself, masked", function():*
			{
				_o.mask = _kid;
				_o.mask = _o;
				return _o.mask.name;
			});
			_o.mask = null;
			_o.blendMode = "add";
			of("blendMode null", function():*
			{
				_o.blendMode = null;
				return "ok";
			});
			of("blendMode after", function():*
			{
				return _o.blendMode;
			});
			of("transform null", function():*
			{
				_o.transform = null;
				return "ok";
			});
			of("colorTransform null", function():*
			{
				_o.transform.colorTransform = null;
				return "ok";
			});
			of("matrix null", function():*
			{
				_o.transform.matrix = null;
				return "ok";
			});
			of("hitTestObject null", function():*
			{
				return _o.hitTestObject(null);
			});
			of("globalToLocal null", function():*
			{
				return _o.globalToLocal(null);
			});
			of("localToGlobal null", function():*
			{
				return _o.localToGlobal(null);
			});
			of("globalToLocal3D null", function():*
			{
				return _o.globalToLocal3D(null);
			});
			of("local3DToGlobal null", function():*
			{
				return _o.local3DToGlobal(null);
			});
			of("no frame script", function():*
			{
				addFrameScript();
				return "ok";
			});
			of("a frame without a script", function():*
			{
				addFrameScript(0, never, 1);
				return "ok";
			});
			of("listen with null", function():*
			{
				_o.addEventListener("x", null);
				return "ok";
			});
			of("listen to null with null", function():*
			{
				_o.addEventListener(null, null);
				return "ok";
			});
			of("stop listening with null", function():*
			{
				_o.removeEventListener("x", null);
				return "ok";
			});
			of("dispatch null", function():*
			{
				return _o.dispatchEvent(null);
			});
		}

		private function loads():void
		{
			of("URLLoader of no URL", function():*
			{
				new URLLoader().load(new URLRequest());
				return "ok";
			});
			of("URLStream of no URL", function():*
			{
				new URLStream().load(new URLRequest());
				return "ok";
			});
			of("Loader of no URL", function():*
			{
				new Loader().load(new URLRequest());
				return "ok";
			});
			of("Sound of no URL", function():*
			{
				new Sound().load(new URLRequest());
				return "ok";
			});

			for each (var method:String in ["GET", "get", "POST", "post", "", " ", "a b", "G\u00cbT", "a/b", "a~b", null])
			{
				of("method " + method, function():*
				{
					const r:URLRequest = new URLRequest("x");
					r.method = method;
					return r.method;
				});
			}
		}

		private function names():void
		{
			of("getDefinitionByName null", function():*
			{
				return getDefinitionByName(null);
			});
			of("getDefinition null", function():*
			{
				return ApplicationDomain.currentDomain.getDefinition(null);
			});
			of("hasDefinition null", function():*
			{
				return ApplicationDomain.currentDomain.hasDefinition(null);
			});
		}

		private function text():void
		{
			const f:TextFormat = new TextFormat();

			for each (var color:* in [0xff112233, 4294967295, 4294967296, "0xff112233", "12", "bad", "", NaN, 1.9, -1.5, true])
			{
				of("color " + color, function():*
				{
					f.color = color;
					return f.color;
				});
			}

			const t:TextField = new TextField();
			t.text = "x";
			f.color = 0xff112233;
			t.setTextFormat(f);
			trace("a field's:", t.getTextFormat().color, t.defaultTextFormat.color);
			t.defaultTextFormat = f;
			trace("its default's:", t.defaultTextFormat.color);
			t.textColor = 0x80ff0000;
			trace("textColor:", t.textColor, t.defaultTextFormat.color);
			f.display = "none";
			of("display null", function():*
			{
				f.display = null;
				return "ok";
			});
			trace("display after:", f.display);
		}

		private function quality():void
		{
			for each (var q:String in ["low", "", "nope", " high", "Medium", "best", "8x8", "8x8linear", "16X16", "16x16LINEAR", "autolow", "autohigh", null])
			{
				of("quality " + q, function():*
				{
					stage.quality = q;
					return stage.quality;
				});
			}

			trace("quality after:", stage.quality);
		}
	}
}
