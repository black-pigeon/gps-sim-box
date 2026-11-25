function report=test_rinex_header()
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
path=fullfile(root,'reference/gps-sdr-sim/brdc0010.22n');
[e,h]=gnss.read_rinex_nav(path);
assert(numel(e)==422 && h.schema==1 && h.version==2);
assert(strcmp(h.source_path,path));
assert(isequal(h.ion_alpha,[.1211e-7 -.7451e-8 -.5960e-7 .1192e-6]));
assert(isequal(h.ion_beta,[.1167e6 -.2458e6 -.6554e5 .1114e7]));
assert(h.utc.a0==.279396772385e-8 && h.utc.a1==.799360577730e-14);
assert(h.utc.tot==147456 && h.utc.week==2191 && h.leap_seconds==18);
text=fileread(path);lines=strsplit(text,newline);
folder=fullfile(root,'build/matlab-tests');if ~exist(folder,'dir'),mkdir(folder);end
tmp=fullfile(folder,'header.nav');cleanup=onCleanup(@() delete(tmp));
optional=contains(lines,'ION ALPHA') | contains(lines,'ION BETA') ...
    | contains(lines,'DELTA-UTC') | contains(lines,'LEAP SECONDS');
write(tmp,strjoin(lines(~optional),newline));
[e2,empty]=gnss.read_rinex_nav(tmp);
assert(isequaln(e,e2) && isempty(empty.ion_alpha) && isempty(empty.ion_beta) ...
    && isempty(empty.utc) && isempty(empty.leap_seconds));
for label={'ION ALPHA','ION BETA','DELTA-UTC','LEAP SECONDS'}
    idx=find(contains(lines,label{1}),1);
    bad=[lines(1:idx) lines(idx:end)];write(tmp,strjoin(bad,newline));
    reject(@() gnss.read_rinex_nav(tmp));
end
idx=find(contains(lines,'ION ALPHA'),1);
for value={'NaN','1+2i','1D',''}
    bad=lines;bad{idx}(3:14)=sprintf('%12s',value{1});
    write(tmp,strjoin(bad,newline));reject(@() gnss.read_rinex_nav(tmp));
end
idx=find(contains(lines,'DELTA-UTC'),1);
bad=lines;bad{idx}(51:59)=sprintf('%9s','2.5');
write(tmp,strjoin(bad,newline));reject(@() gnss.read_rinex_nav(tmp));
idx=find(contains(lines,'LEAP SECONDS'),1);
bad=lines;bad{idx}(1:6)=sprintf('%6s','128');
write(tmp,strjoin(bad,newline));reject(@() gnss.read_rinex_nav(tmp));
report=struct('records',numel(e),'optional_records',4,'negative_cases',10);
fprintf('RINEX optional header parsing and rejection tests passed\n');
end
function write(path,text)
fid=fopen(path,'w');assert(fid>=0);c=onCleanup(@() fclose(fid));fprintf(fid,'%s',text);
end
function reject(f)
bad=false;try,f();catch ex,bad=startsWith(ex.identifier,'gnss:');end
assert(bad,'Invalid RINEX header was accepted');
end
