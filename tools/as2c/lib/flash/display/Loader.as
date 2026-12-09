// flash.display.Loader written in AS3. A picture of the game's own files (load(URLRequest) of a .png /
// .jpg / .gif) becomes a Bitmap; anything else (a SWF: loadBytes of an embedded movie, a sponsor
// intro; a URL on the network) cannot run on the console: ADAPTATION, the load completes with an empty
// one-frame MovieClip as content (a network URL: IOErrorEvent #2035 "URL Not Found", as offline Flash).
// The sounds such a SWF starts in its first frame are played when they are plain samples (SwfSound.as: programs
// made a SWF around samples they computed, the way to play them before Flash Player 10).
// Events on contentLoaderInfo between frames: OPEN, PROGRESS, INIT, COMPLETE (Flash's order).
package flash.display
{
	import flash.events.Event;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.media.SwfSound;
	import flash.net.URLRequest;
	import flash.utils.ByteArray;
	import flash.utils.TimerQueue;

	public class Loader extends DisplayObjectContainer
	{
		private var _info:LoaderInfo = new LoaderInfo();
		private var _content:DisplayObject;
		// the load that has not finished yet (TimerQueue id, 0: none): close(), unload() and a new load()
		// cancel it; it completed anyway and the first of two loads was reported under the second's URL
		// (audit OT-02, 2026-11-25)
		private var _pending:uint = 0;
		// counts the cancels: a load whose events are being sent stops sending them when a listener of
		// one of them cancels it (unload, close, another load): its INIT and COMPLETE came after an
		// unload, or a second COMPLETE for the new URL (audit DS-05, 2026-11-26)
		private var _gen:uint = 0;

		private function cancel():void
		{
			_gen++;
			if (_pending != 0) {
				TimerQueue.remove(_pending);
				_pending = 0;
			}
		}
		public var uncaughtErrorEvents:Object;

		public function Loader()
		{
			super();
			_info.loader = this;
		}

		public function get content():DisplayObject { return _content; }
		public function get contentLoaderInfo():LoaderInfo { return _info; }

		public static function isPicture(url:String):Boolean
		{
			var u:String = url == null ? "" : url.toLowerCase().split("?")[0];
			return endsWith(u, ".png") || endsWith(u, ".jpg") || endsWith(u, ".gif") || endsWith(u, ".jpeg");
		}

		// `u.lastIndexOf(x) == u.length - x.length` alone was true for a name one character shorter than x
		// (-1 == -1): a 3-letter name without an extension ("abc", "swf") was loaded as a picture (2026-11-22)
		private static function endsWith(u:String, x:String):Boolean
		{
			return u.length >= x.length && u.lastIndexOf(x) == u.length - x.length;
		}

		// the IOErrorEvent #2035 of a URL that cannot be loaded, once after the current frame
		private function failSoon(url:String):void
		{
			var self:Loader = this;
			_pending = TimerQueue.add(function():void {
				self._pending = 0;
				self._info.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2035: URL Not Found. URL: " + url, 2035));
			}, 0, [], false);
		}

		public function load(request:URLRequest, context:Object = null):void
		{
			var url:String = request == null ? null : request.url;
			cancel();
			_info.url = url;
			if (KongregateOffline.isApiUrl(url)) {
				finish(new KongregateOffline()); // ADAPTATION: KongregateOffline.as
				return;
			}
			if (url != null && url.indexOf("://") > 0) {
				failSoon(url);
				return;
			}
			if (isPicture(url) && !NativePicture.exists(url)) {
				// a picture that is not in the game's files: Flash's IOErrorEvent #2035, as for a URL. It
				// completed with an empty Bitmap (code scan KS-68)
				failSoon(url);
				return;
			}
			if (isPicture(url))
				finish(new Bitmap(NativePicture.load(url)));
			else
				finish(new MovieClip());
		}

		public function loadBytes(bytes:Object, context:Object = null):void
		{
			// a PNG becomes a Bitmap, as in Flash (it was an empty MovieClip, 2026-11-22). JPEG and GIF
			// are not decoded here (ADAPTATION: an empty MovieClip, as before)
			cancel();
			var picture:BitmapData = decodePng(bytes as ByteArray);
			if (picture != null) {
				finish(new Bitmap(picture));
				return;
			}
			var mc:MovieClip = new MovieClip();
			mc.setTimeline(swfFrames(bytes as ByteArray));
			finish(mc, SwfSound.read(bytes as ByteArray));
		}

		// A PNG file -> BitmapData (null: not a PNG, or one this cannot read). Bit depths 1, 2, 4, 8, 16;
		// grey, RGB, palette (with tRNS), grey + alpha, RGBA; the five row filters; not interlaced (Adam7).
		public static function decodePng(b:ByteArray):BitmapData
		{
			if (b == null || b.length < 33 || b[0] != 0x89 || b[1] != 0x50 || b[2] != 0x4E || b[3] != 0x47)
				return null;
			var keep:String = b.endian;
			var keepPos:uint = b.position;
			b.endian = "bigEndian";
			b.position = 8;
			var w:int = 0, h:int = 0, depth:int = 0, ctype:int = 0, interlace:int = 0;
			var palette:Array = [];
			var alphas:Array = [];
			var trnsGrey:int = -1;
			var data:ByteArray = new ByteArray();
			while (b.position + 8 <= b.length) {
				var len:uint = b.readUnsignedInt();
				var type:String = b.readUTFBytes(4);
				var start:uint = b.position;
				if (start + len > b.length)
					break;
				if (type == "IHDR") {
					w = b.readInt();
					h = b.readInt();
					depth = b.readUnsignedByte();
					ctype = b.readUnsignedByte();
					b.readUnsignedByte();
					b.readUnsignedByte();
					interlace = b.readUnsignedByte();
				} else if (type == "PLTE") {
					for (var p:uint = 0; p + 3 <= len; p += 3)
						palette.push((b[start + p] << 16) | (b[start + p + 1] << 8) | b[start + p + 2]);
				} else if (type == "tRNS") {
					if (ctype == 3)
						for (var t:uint = 0; t < len; t++)
							alphas.push(b[start + t]);
					else if (ctype == 0 && len >= 2)
						trnsGrey = (b[start] << 8) | b[start + 1];
				} else if (type == "IDAT") {
					data.writeBytes(b, start, len);
				} else if (type == "IEND") {
					break;
				}
				b.position = start + len + 4; // the chunk's CRC is not checked
			}
			b.endian = keep;
			b.position = keepPos;
			if (w <= 0 || h <= 0 || interlace != 0 || data.length == 0)
				return null;
			var channels:int = ctype == 2 ? 3 : ctype == 4 ? 2 : ctype == 6 ? 4 : 1;
			if (ctype != 0 && ctype != 2 && ctype != 3 && ctype != 4 && ctype != 6)
				return null;
			try {
				data.uncompress();
			} catch (e:Error) {
				return null;
			}
			var bpp:int = Math.max(1, (channels * depth) >> 3); // bytes per pixel for the filters
			var stride:int = (w * channels * depth + 7) >> 3;
			if (data.length < (stride + 1) * h)
				return null;
			var bd:BitmapData = new BitmapData(w, h, true, 0);
			var prev:Array = new Array(stride);
			var row:Array = new Array(stride);
			var i:int;
			for (i = 0; i < stride; i++)
				prev[i] = 0;
			var at:uint = 0;
			for (var y:int = 0; y < h; y++) {
				var filter:int = data[at++];
				for (i = 0; i < stride; i++) {
					var x0:int = data[at++];
					var a:int = i >= bpp ? row[i - bpp] : 0;
					var up:int = prev[i];
					var c:int = i >= bpp ? prev[i - bpp] : 0;
					if (filter == 1)
						x0 += a;
					else if (filter == 2)
						x0 += up;
					else if (filter == 3)
						x0 += (a + up) >> 1;
					else if (filter == 4) {
						var pp:int = a + up - c;
						var pa:int = Math.abs(pp - a), pb:int = Math.abs(pp - up), pc:int = Math.abs(pp - c);
						x0 += (pa <= pb && pa <= pc) ? a : (pb <= pc ? up : c);
					}
					row[i] = x0 & 255;
				}
				for (var x:int = 0; x < w; x++)
					bd.setPixel32(x, y, pngPixel(row, x, ctype, depth, palette, alphas, trnsGrey));
				var swap:Array = prev;
				prev = row;
				row = swap;
			}
			return bd;
		}

		// sample number n of a row (depth bits each; 16 bits: the high byte)
		private static function pngSample(row:Array, n:int, depth:int):int
		{
			if (depth == 8)
				return row[n];
			if (depth == 16)
				return row[n * 2];
			var bit:int = n * depth;
			var v:int = (row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
			return ctypeScale(v, depth);
		}

		private static function ctypeScale(v:int, depth:int):int
		{
			return depth == 1 ? v * 255 : depth == 2 ? v * 85 : depth == 4 ? v * 17 : v;
		}

		private static function pngPixel(row:Array, x:int, ctype:int, depth:int, palette:Array, alphas:Array, trnsGrey:int):uint
		{
			if (ctype == 3) {
				var bit:int = x * depth;
				var index:int = depth == 8 ? row[x] : (row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
				var rgb:uint = index < palette.length ? palette[index] : 0;
				var al:uint = index < alphas.length ? alphas[index] : 255;
				return (al << 24) | rgb;
			}
			if (ctype == 0) {
				var gb:int = x * depth;
				var raw:int = depth == 16 ? (row[x * 2] << 8) | row[x * 2 + 1] : depth == 8 ? row[x] :
					(row[gb >> 3] >> (8 - depth - (gb & 7))) & ((1 << depth) - 1);
				var g:int = depth == 16 ? row[x * 2] : depth == 8 ? raw : ctypeScale(raw, depth);
				var ga:uint = (trnsGrey >= 0 && raw == trnsGrey) ? 0 : 255;
				return (ga << 24) | (g << 16) | (g << 8) | g;
			}
			var n:int = ctype == 2 ? 3 : ctype == 4 ? 2 : 4;
			var s0:int = pngSample(row, x * n, depth), s1:int = pngSample(row, x * n + 1, depth);
			if (ctype == 4)
				return (uint(s1) << 24) | (s0 << 16) | (s0 << 8) | s0;
			var s2:int = pngSample(row, x * n + 2, depth);
			var s3:int = ctype == 6 ? pngSample(row, x * n + 3, depth) : 255;
			return (uint(s3) << 24) | (s0 << 16) | (s1 << 8) | s2;
		}

		// the frame count in a SWF header: "FWS" (plain) or "CWS" (zlib after the 8 header bytes), then a
		// RECT (5 bits of size, 4 values), frame rate (2 bytes), frame count (2 bytes, little endian).
		// "ZWS" (LZMA) or anything else: 1.
		public static function swfFrames(b:ByteArray):int
		{
			if (b == null || b.length < 9)
				return 1;
			var sig:String = String.fromCharCode(b[0], b[1], b[2]);
			var body:ByteArray = new ByteArray();
			if (sig == "CWS") {
				body.writeBytes(b, 8);
				try {
					body.uncompress();
				} catch (e:Error) {
					return 1;
				}
			} else if (sig == "FWS") {
				body.writeBytes(b, 8, Math.min(64, b.length - 8)); // the header alone (a SWF around a song: 5 MB)
			} else {
				return 1;
			}
			if (body.length < 1)
				return 1;
			var nbits:int = body[0] >> 3;
			var at:int = int((5 + 4 * nbits + 7) / 8) + 2;
			if (body.length < at + 2)
				return 1;
			var n:int = body[at] | (body[at + 1] << 8);
			return n > 0 ? n : 1;
		}

		private function finish(c:DisplayObject, sounds:Array = null):void
		{
			var self:Loader = this;
			var gen:uint = _gen;
			_pending = TimerQueue.add(function():void {
				self._pending = 0;
				self.removeChildren();
				self._content = c;
				self._info.content = c;
				// the size of what was loaded (a picture's; a movie's own, 0 here) (KS-69)
				var bm:Bitmap = c as Bitmap;
				self._info.width = bm != null && bm.bitmapData != null ? bm.bitmapData.width : 0;
				self._info.height = bm != null && bm.bitmapData != null ? bm.bitmapData.height : 0;
				c.loadedBy = self._info; // content.loaderInfo == contentLoaderInfo (OT-03)
				self.addChild(c);
				for each (var s:SwfSound in sounds)
					s.start();
				self._info.dispatchEvent(new Event(Event.OPEN));
				if (self._gen != gen)
					return;
				self._info.dispatchEvent(new ProgressEvent(ProgressEvent.PROGRESS, false, false, 1, 1));
				if (self._gen != gen)
					return;
				self._info.dispatchEvent(new Event(Event.INIT));
				if (self._gen != gen)
					return;
				self._info.dispatchEvent(new Event(Event.COMPLETE));
			}, 0, [], false);
		}

		public function unload():void
		{
			cancel();
			removeChildren();
			_content = null;
			_info.content = null; // the old content is not held through contentLoaderInfo (OT-03)
			_info.dispatchEvent(new Event(Event.UNLOAD));
		}

		public function unloadAndStop(gc:Boolean = true):void { unload(); }
		public function close():void
		{
			cancel();
		}
	}
}
