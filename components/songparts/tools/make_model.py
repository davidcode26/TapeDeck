#!/usr/bin/env python3
"""Makes the model that songparts/coreml.h runs, out of LAION's CLAP: python3 tools/make_model.py [FOLDER]

It leaves FOLDER/Ear8.mlpackage, about 70 MB: CLAP's audio half with its weights as 8-bit numbers, for Core ML (macOS 15, iOS 18).
Its input is what songparts_spectrum makes, 1 x 1001 x 64; its output a vector of 512 numbers, of length 1.

Needs a Mac, Python 3 and what tools/requirements.txt lists:   python3 -m venv env && env/bin/pip install -r tools/requirements.txt
The first run downloads CLAP (laion/larger_clap_music_and_speech, Apache License 2.0, about 0.8 GB) from Hugging Face.
Before use, Xcode compiles it:   xcrun coremlcompiler compile FOLDER/Ear8.mlpackage FOLDER
"""
import os, sys, time, warnings
warnings.filterwarnings('ignore')
import numpy as np, torch
import transformers.models.clap.modeling_clap as mc
from transformers import ClapModel

CLAP = 'laion/larger_clap_music_and_speech'
out = sys.argv[1] if len(sys.argv) > 1 else '.'
os.makedirs(out, exist_ok=True)

M = ClapModel.from_pretrained(CLAP, attn_implementation='eager').eval()

class Ear(torch.nn.Module):
    """CLAP's audio encoder for one stretch of 10 s that needs no cutting: without the steps that Core ML can't do"""
    def __init__(s, m):
        super().__init__()
        s.a = m.audio_model.audio_encoder
        s.p = m.audio_projection
        # 1001 moments become 1024, as CLAP's own code stretches them
        s.register_buffer('stretch', torch.nn.functional.interpolate(torch.eye(1001)[None, None], (1024, 1001), mode='bicubic', align_corners=True)[0, 0])
        b = s.a.batch_norm
        s.register_buffer('by', (b.weight / torch.sqrt(b.running_var + b.eps)).detach())
        s.register_buffer('mean', (b.running_mean - b.bias / s.by).detach())
    def forward(s, x):                                       # x: 1 x 1001 x 64, the mel spectrum in dB
        x = torch.matmul(s.stretch, (x - s.mean) * s.by)
        h = x.reshape(4, 256, 64).permute(0, 2, 1).reshape(1, 1, 256, 256)
        a = s.a
        h = a.patch_embed(h, None)
        for i, l in enumerate(a.layers): h = l(h, a.input_resolutions[i], False, False)[0]
        v = s.p(a.norm(h).mean(1))
        return v / torch.sqrt((v * v).sum(-1, keepdim=True))

ear = Ear(M)
X = torch.randn(1, 1001, 64) * 15 - 30
with torch.no_grad():
    ref = torch.nn.functional.normalize(M.audio_projection(M.audio_model(input_features=X[:, None], is_longer=torch.zeros(1, 1, dtype=torch.bool)).pooler_output), dim=-1)

# The windows, one stretch at a time: five dimensions are enough, and Core ML has no more
def part(x, w): _, H, W, C = x.shape; return x.reshape(H // w, w, W // w, w, C).permute(0, 2, 1, 3, 4).reshape((H // w) * (W // w), w, w, C)
def back(x, w, H, W): C = x.shape[-1]; return x.reshape(H // w, W // w, w, w, C).permute(0, 2, 1, 3, 4).reshape(1, H, W, C)
mc.window_partition = part
mc.window_reverse = back
with torch.no_grad(): v = ear(X)
off = float((v - ref).abs().max())
print('the changed steps give what CLAP gives: off by at most %.1e' % off, flush=True)
if off > 1e-3: sys.exit('that is too much: this version of transformers does it another way')

import coremltools as ct
import coremltools.optimize.coreml as o
t = time.time()
with torch.no_grad(): program = torch.export.export(ear, (X,)).run_decompositions({})
m = ct.convert(program, minimum_deployment_target=ct.target.iOS18, compute_precision=ct.precision.FLOAT16, convert_to='mlprogram')
q = o.linear_quantize_weights(m, o.OptimizationConfig(o.OpLinearQuantizerConfig(mode='linear_symmetric', dtype='int8', granularity='per_channel')))
at = os.path.join(out, 'Ear8.mlpackage')
q.save(at)
print('converted in %.0f s: %s' % (time.time() - t, at), flush=True)

name = list(q.input_description)[0]
got = np.asarray(list(q.predict({name: X.numpy().astype(np.float32)}).values())[0], dtype=np.float32).reshape(-1)
like = float((got / np.linalg.norm(got)) @ ref.numpy().reshape(-1))
print('what it says of noise, against CLAP: likeness %.4f' % like)
if like < 0.98: sys.exit('that is too little: the model is not good')
