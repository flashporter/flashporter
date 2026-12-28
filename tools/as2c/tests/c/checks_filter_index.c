/* Reading placement headers for prefetch must skip filter records without
   constructing every future filter. Two different records, read out of order. */
static int check_filter_index(int argc, char **argv)
{
	(void)argc, (void)argv;
	As3Bytes *bytes = As3Bytes_new();
	for (int i = 0; i < 2; i++) {
		As3Bytes_writeByte(bytes, 0);
		As3Bytes_writeByte(bytes, 1);
		for (int j = 0; j < 30; j++) {
			As3Bytes_writeByte(bytes, 0);
		}
		As3Bytes_writeByte(bytes, 32);
		/* a glow with a colour and three numbers, then a blur with two */
		const uint8_t record[] = {1, 2, 1, 0, 1, 3, 0, 0, 0, 0, 63, 128, 0, 0, 7,
			64, 0, 0, 0, 64, 64, 0, 0, 63, 128, 0, 0};
		const uint8_t blur[] = {1, 1, 2, 0, 0, 2, 64, 128, 0, 0, 64, 0, 0, 0};
		for (size_t j = 0; j < (i ? sizeof blur : sizeof record); j++) {
			As3Bytes_writeByte(bytes, i ? blur[j] : record[j]);
		}
		As3Bytes_writeByte(bytes, 0);
		As3Bytes_writeByte(bytes, 0);
	}
	bytes->position = 0;
	SwfFrames *frames = SwfFrames_new(bytes, 2, 0);
	SwfPlace *place = SwfPlace_new();
	int second = SwfFrames_first(frames, 1);
	if (second != 64 || SwfFrames_head(frames, place, 2) != 60 ||
			List_getObj(frames->_filters, 0) || List_getObj(frames->_filters, 1)) {
		printf("prefetch decoded future filters or lost the next record\n");
		return 1;
	}
	if (SwfFrames_read(frames, place, second) != 109 || !place->filters ||
			List_getObj(frames->_filters, 0) || List_length(place->filters) != 1) {
		return 1;
	}
	As3List *saved = place->filters;
	BlurFilter *b = List_getObj(saved, 0);
	if (!b || b->blurX != 4 || b->blurY != 2 || b->quality != 2 ||
			SwfFrames_read(frames, place, 2) != 60 || !place->filters || place->filters == saved ||
			SwfFrames_read(frames, place, second) != 109 || place->filters != saved) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
