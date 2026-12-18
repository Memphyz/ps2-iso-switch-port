#!/usr/bin/env python3
"""Build Ghost Rider's VU1 micro memory images from the executable, without playing.

vu1_from_elf.py <SLUS_213.06> <out folder> <heads.txt>

upstream/ghost-rider-pc/jogo/vu1_receita.json lists, for each micro memory state seen in the game, which pieces of the
executable fill it (destination, file offset, size) and the SHA-1 of the result, plus the entry points. The images go to
the folder vu1n_gen.py reads (data/ghostrider/vu1_capture) and the entry points to the profile's vu1n_heads.txt.
"""
import hashlib
import json
import os
import sys

RECIPE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'upstream', 'ghost-rider-pc', 'jogo', 'vu1_receita.json')


def main():
    elf = open(sys.argv[1], 'rb').read()
    recipe = json.load(open(RECIPE, encoding='utf-8'))
    if hashlib.sha1(elf).hexdigest() != recipe['elf_sha1']:
        sys.exit('this is not the executable the recipe was made for')
    os.makedirs(sys.argv[2], exist_ok=True)
    for name, state in recipe['estados'].items():
        image = bytearray(recipe['tamanho'])
        for destination, offset, size in state['segmentos']:
            image[destination:destination + size] = elf[offset:offset + size]
        if hashlib.sha1(image).hexdigest() != state['sha1']:
            sys.exit('state %s does not match its SHA-1' % name)
        with open(os.path.join(sys.argv[2], 'elf_%s.bin' % name), 'wb') as f:
            f.write(image)
    heads = sorted({int(entry[1], 16) for entry in recipe['inicios'] + recipe['contagem']})
    with open(sys.argv[3], 'w', newline='\n') as f:
        f.writelines('%04x\n' % pc for pc in heads)
    print(len(recipe['estados']), 'images,', len(heads), 'entry points')


if __name__ == '__main__':
    main()
