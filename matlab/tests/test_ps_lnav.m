function report=test_ps_lnav()
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
x=jsondecode(fileread(fullfile(root,'build/reference/ps-lnav.json')));
reference=jsondecode(fileread(fullfile(root,'build/reference/gps-reference.json')));
assert(isequal(x.word_vectors,reference.lnav_words),'PS parity differs from independent C reference');
e=struct('svid',1,'week',2190,'toc_week',2190,'toe',518400,'toc',518400, ...
    'iode',45,'iodc',301,'code_l2',2,'l2_pflag',0,'health',0,'ura',2.4, ...
    'sqrta',5153.5,'ecc',1000*2^-33,'m0',-pi/2,'omg0',pi/4,'inc0',pi/8,'aop',-pi/4, ...
    'deltan',3*pi*2^-43,'omgdot',-100*pi*2^-43,'idot',-9*pi*2^-43, ...
    'crs',-100*2^-5,'crc',200*2^-5,'cuc',-30*2^-29,'cus',40*2^-29, ...
    'cic',-50*2^-29,'cis',60*2^-29,'af0',-3*2^-31,'af1',7*2^-43,'af2',-2*2^-55,'tgd',-4*2^-31);
v=struct('start_time',gnss.gps_time(2190,510000),'end_time',gnss.gps_time(2191,8000));
[p4,p5]=gnss.gps_lnav_almanac_pages(struct([]),gnss.gps_time(2190,516096),63*ones(1,32),zeros(1,32),zeros(1,32),v);
h=struct('ion_alpha',zeros(1,4),'ion_beta',zeros(1,4),'utc',struct('a0',0,'a1',0,'week',2190,'tot',0),'leap_seconds',18);
p4{18}=gnss.gps_lnav_iono_utc(h,struct('week',2190,'dn',1,'delta_tlsf',18),v);
[p4,p5]=gnss.gps_lnav_complete_simulation(p4,p5,v,'GPS SIM TEST');
for k=1:25
    assert(isequal(double(p4{k}.payload),reshape(x.pages(k,:),1,8)));
    assert(isequal(double(p5{k}.payload),reshape(x.pages(k+25,:),1,8)));
end
assert(p4{13}.payload(1)==hex2dec('748000') && p4{17}.payload(1)==hex2dec('774750'));
o=struct('fit_flag',0,'aodo',31,'alert',1,'anti_spoof',1,'integrity',1);count=0;
for k=1:numel(x.streams)
    s=x.streams(k);if k==5,e.toe=604768;e.toc=e.toe;end
    expected=gnss.gps_lnav_stream(e,gnss.gps_time(s.week,s.tow),o,s.previous,p4,p5,24,s.frames);
    assert(isequal(double(reshape(expected.words',[],1)),s.words));
    count=count+numel(s.words);
end
report=struct('words',count,'word_vectors',numel(x.word_vectors),'streams',numel(x.streams), ...
    'pages',50,'week_wrap',true,'scope','Explicit simulation pages; not real broadcast reserved content');
fprintf('PS LNAV: %d words, 50 pages and 232 parity vectors match independent models\n',count);
end
