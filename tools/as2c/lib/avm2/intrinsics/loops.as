// avm2.intrinsics.loops: the bytecode's own for-in steps (hasnext2, nextname, nextvalue), for a loop that a SWF's code
// jumps into or out of so that no `for (.. in ..)` can be written (tools/as3export writes a state machine there; not a
// package of Flash). index: 0 before the first, then 1, 2, ...; nextIndex gives 0 after the last.
// The names and values are listed when a loop starts, as for our `for each`.
package avm2.intrinsics.loops
{
	import flash.utils.Dictionary;

	internal var _lists:Dictionary; // object -> {names, values}: of the loops that run

	public function nextIndex(object:*, index:int):int
	{
		if (object == null)
			return 0;
		if (_lists == null)
			_lists = new Dictionary();
		if (index == 0) {
			var names:Array = [], values:Array = [];
			for (var name:* in object) {
				names.push(name);
				values.push(object[name]);
			}
			_lists[object] = {names: names, values: values};
		}
		if (_lists[object] != null && index < _lists[object].names.length)
			return index + 1;
		delete _lists[object];
		return 0;
	}

	public function nameAt(object:*, index:int):*
	{
		return _lists[object].names[index - 1];
	}

	public function valueAt(object:*, index:int):*
	{
		return _lists[object].values[index - 1];
	}
}
