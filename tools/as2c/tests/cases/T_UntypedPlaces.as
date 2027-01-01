package
{
// Places of the program that read, index and write values without a type (as3rt.h dyn_index_n, dyn_length, dyn_num_site, dyn_set_site:
// a list is read at once, a write remembers the class it saw). Each place sees several kinds of value in turn, twice, so that
// what it remembered of one never answers for another.
public class T_UntypedPlaces
{
	private static function at(x:*, i:Number):String
	{
		try { return String(x[i]); } catch (e:Error) { return "e" + e.errorID; }
		return "";
	}

	private static function numberAt(x:*, i:int):Number
	{
		var n:Number = 0;
		n = x[i] * 2;
		return n;
	}

	private static function len(x:*):String
	{
		try { return String(x.length); } catch (e:Error) { return "e" + e.errorID; }
		return "";
	}

	private static function sum(rows:*):Number
	{
		var n:Number = 0;
		for (var y:int = 0; y < rows.length; y++)
			for (var x:int = 0; x < rows[y].length; x++)
				n += rows[y][x];
		return n;
	}

	private static function put(x:*, v:*):String
	{
		try { x.size = v; return String(x.size); } catch (e:Error) { return "e" + e.errorID; }
		return "";
	}

	private static function grow(x:*):String
	{
		try { x.size += 2; return String(x.size); } catch (e:Error) { return "e" + e.errorID; }
		return "";
	}

	private static function half(x:*):Number { return x.size / 2; }

	public static function run():void
	{
		var bytes:ByteArray = new ByteArray();
		bytes.writeByte(7);
		bytes.writeByte(200);
		var holes:Array = [1, , 3];
		holes[1000000] = "far";
		var dict:Dictionary = new Dictionary();
		dict[1] = "one";
		var v:Vector.<int> = new <int>[4, 5, 6];
		var values:Array = [[10, "b", null, 2.5], [1, 2, 3], [0.5, 1.5], holes, {1: "in", length: "own"}, dict, null];
		for (var turn:int = 0; turn < 2; turn++) {
			var out:String = "";
			for each (var x:* in values)
				out += at(x, 1) + " " + at(x, 9) + " " + at(x, 1.5) + " " + at(x, -1) + " " + len(x) + "; ";
			trace(out);
			trace(at(v, 1), at(v, 9), len(v), at(bytes, 1), len(bytes), len("text"), len(""));
		}
		trace(at(holes, 1000000), at([1, 2], NaN), numberAt([1, 2, 3], 2), numberAt(["7", "x"], 0), numberAt(["7", "x"], 1), numberAt(v, 1), numberAt(bytes, 1), numberAt([], 3));
		trace(sum([[1, 2], [3], [], [4.5]]), sum([v, [1]]), sum([]));

		var plain:UntypedSize = new UntypedSize(), sub:UntypedSizeSub = new UntypedSizeSub(), set:UntypedSizeSet = new UntypedSizeSet();
		var open:UntypedSizeOpen = new UntypedSizeOpen(), other:UntypedSizeText = new UntypedSizeText();
		for (turn = 0; turn < 3; turn++) {
			trace(put(plain, 3.75), put(sub, 4.25), put(set, 5), put(open, "free"), put({}, 7), put(other, 12), put(plain, "8"), put(null, 1));
			trace(grow(plain), grow(sub), grow(set), grow({size: "a"}), grow(other), grow(open), half(plain), half(set), half({size: "9"}), half(other));
		}
		trace(set.log);
	}
}
}
import flash.utils.ByteArray;
import flash.utils.Dictionary;
class UntypedSize { public var size:int = 0; }
class UntypedSizeSub extends UntypedSize { public var more:int = 1; }
class UntypedSizeSet
{
	public var log:String = "";
	private var _size:Number = 0;
	public function get size():Number { return _size; }
	public function set size(n:Number):void { _size = n * 10; log += n + ","; }
}
dynamic class UntypedSizeOpen { public var name:String = "open"; }
class UntypedSizeText { public var size:String = ""; }
