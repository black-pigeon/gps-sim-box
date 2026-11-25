function test_synth()
% Chunk boundary must not reset code, carrier or navigation event cursor.
cfg=struct('prn',1,'sample_rate',7.68e6,'code_hz',1.023e6, ...
    'code_phase_chips',0,'carrier_hz',1000,'carrier_phase_cycles',0,'amplitude',0.5);
events=struct('sample',uint64([0 100]),'sign',[1 -1],'end_sample',uint64(200));
iq=gnss.synth_float(cfg,uint64(0),200,events);
a=gnss.synth_float(cfg,uint64(0),100,events);
b=gnss.synth_float(cfg,uint64(100),100,events);
assert(isequal(iq,[a b]),'Chunked synthesis resets a phase or symbol cursor');
assert(abs(iq(1)+0.5)<1e-15,'PRN binary-to-bipolar sign');
assert(max(abs(abs(iq)-0.5))<1e-14);
cfg.carrier_hz=0;cfg.code_hz=0;
pure=gnss.synth_float(cfg,uint64(0),200,events);
assert(all(real(pure(1:100))==-0.5) && all(real(pure(101:200))==0.5));
failed=false;
try,gnss.synth_float(cfg,uint64(0),200,struct('sample',uint64(20),'sign',1,'end_sample',uint64(200)));
catch ex,failed=startsWith(ex.identifier,'gnss:');end
assert(failed,'Missing initial navigation sign accepted');
failed=false;
try,gnss.synth_float(cfg,uint64(100),101,events);
catch ex,failed=startsWith(ex.identifier,'gnss:');end
assert(failed,'Navigation data past its valid end was accepted');
% Independent integer arithmetic: 1.023 MHz / 7.68 MHz = 341/2560.
cfg.code_hz=1.023e6;cfg.carrier_hz=0;
n=120320;code=gnss.gps_ca(1);
expected=cfg.amplitude*(1-2*double(code(mod(floor(n*341/2560),1023)+1)));
coverage=struct('sample',0,'sign',1,'end_sample',n+1);
actual=gnss.synth_float(cfg,n,1,coverage);
assert(actual==expected,'Exact sample-to-chip boundary is one chip early');
cfg.code_hz=0;cfg.carrier_hz=cfg.sample_rate/2;
n=1e12;coverage.end_sample=n+8;
actual=gnss.synth_float(cfg,n,8,coverage);
expected=-cfg.amplitude*(-1).^(0:7);
assert(max(abs(actual-expected))<1e-14,'Large accepted index loses carrier phase');
failed=false;
try,gnss.synth_float(cfg,flintmax-100,8,struct('sample',0,'sign',1,'end_sample',flintmax));
catch ex,failed=startsWith(ex.identifier,'gnss:');end
assert(failed,'Unsafe absolute phase arithmetic was accepted');
cfg.carrier_hz=-1000.5;cfg.carrier_rate_ratio=[-2001 15360000];
coverage.end_sample=200;
actual=gnss.synth_float(cfg,0,200,coverage);
expected=-cfg.amplitude*exp(-2i*pi*((0:199)*2001/15360000));
assert(max(abs(actual-expected))<1e-14,'Explicit fractional carrier ratio has wrong sign');
cfg=rmfield(cfg,'carrier_rate_ratio');failed=false;
try,gnss.synth_float(cfg,0,200,coverage);
catch ex,failed=strcmp(ex.identifier,'gnss:SynthRatio');end
assert(failed,'Fractional rate was silently rationalized');
fprintf('Short IQ synthesis and chunk continuity tests passed\n');
end
