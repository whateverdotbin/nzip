AD := assets
BD := build
ID := include 
CC := gcc
files := CRC32.c sw.c gzip.c

nzip: $(files)
	$(CC) -o $(BD)/$@ -I$(ID) $^

img: $(AD)/IMAGE.jpg $(BD)/nzip
	$(BD)/nzip $(BD)/image.gz < $<

txt: $(AD)/file.txt $(BD)/nzip
	$(BD)/nzip $(BD)/file.gz < $<

clean: 
	rm -r $(BD)/*
.PHONY: clean
