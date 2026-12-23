// Blocks of every size (as3gc.c: the small-block pool's size classes up to 4 KB, larger blocks from
// malloc): strings and arrays from 1 to 20 000 bytes, every second one kept, the rest dropped, then
// checked after more garbage. A slot handed out twice or freed while in use shows as a wrong sum.
public class T_BlockSizes
{
	private static function text(n:int, c:int):String
	{
		var s:String = "";
		for (var i:int = 0; i < n && i < 26 * 27; i++)
			s += String.fromCharCode(65 + (c + i) % 26);
		// (the long ones by doubling: letter by letter the stress run collected 135 000 times for them, over 100 s)
		while (s.length < n)
			s += s;
		return s.length > n ? s.substr(0, n) : s;
	}

	public static function run():void
	{
		var kept:Array = [];
		var sizes:Array = [1, 7, 8, 9, 15, 16, 17, 31, 33, 63, 65, 100, 200, 300, 500, 700, 1000, 1500, 2000, 3000,
			4000, 4100, 5000, 9000, 20000];
		for (var round:int = 0; round < 3; round++)
			for (var i:int = 0; i < sizes.length; i++) {
				var s:String = text(sizes[i], i + round);
				var a:Array = [];
				for (var k:int = 0; k < sizes[i] / 50 + 1; k++)
					a.push(k);
				if ((i + round) % 2 == 0)
					kept.push([s, a]);
			}
		var junk:Array;
		for (i = 0; i < 2000; i++)
			junk = [text(i % 40, i), i];
		var chars:int = 0, items:int = 0, check:int = 0;
		for each (var pair:Array in kept) {
			chars += pair[0].length;
			items += pair[1].length;
			check += pair[0].charCodeAt(pair[0].length - 1) + pair[1][pair[1].length - 1];
		}
		trace(kept.length, chars, items, check);
	}
}
