function report=test_ps_navigation()
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
path=fullfile(root,'build/reference/ps-navigation.json');
assert(exist(path,'file')==2,'Production PS C navigation vectors missing');
ref=jsondecode(fileread(path));pages=0;records=0;
% JSON object keys containing slashes are renamed by MATLAB jsondecode.
% Explicit path/value records must survive export into the final report.
assert(isfield(ref.production_source,'files'),'Source provenance needs explicit path records');
sources=ref.production_source.files;
assert(any(strcmp({sources.path},'app/gnss/sem_reader.c')));
for k=1:numel(sources)
    assert(exist(fullfile(root,sources(k).path),'file')==2);
end
fields={'ecc','delta_i','omgdot','sqrta','omg0','aop','m0','af0','af1'};
for k=1:numel(ref.datasets)
    d=ref.datasets(k);epoch=gnss.gps_time(d.almanac.week,d.almanac.toa);
    v=struct('start_time',gnss.gps_time(epoch.week,epoch.tow-60), ...
        'end_time',gnss.gps_time(epoch.week,epoch.tow+60));
    health=63*ones(1,32);config=zeros(1,32);as_flags=config;almanacs=struct([]);
    for j=1:numel(d.almanac.sv)
        raw=d.almanac.sv(j);sv=raw.svid;
        a=rmfield(raw,{'health6','config','as_flag','svn','ura_index'});
        a.week=epoch.week;a.toa=epoch.tow;
        health(sv)=raw.health6;config(sv)=raw.config;as_flags(sv)=raw.as_flag;
        [~,back]=gnss.gps_lnav_almanac(a,v);
        cback=d.back_almanac.sv(j);
        for key=fields
            % Same quantized integer is required; allow only float/pi roundoff.
            scale=max(abs(back.(key{1})),realmin);
            assert(abs(back.(key{1})-cback.(key{1}))<=8*eps(scale));
        end
        if raw.health6~=63
            if isempty(almanacs),almanacs=a;else,almanacs(end+1)=a;end %#ok<AGROW>
        end
        records=records+1;
    end
    [p4,p5]=gnss.gps_lnav_almanac_pages(almanacs,epoch,health,config,as_flags,v);
    [p4{18},b]=gnss.gps_lnav_iono_utc(d.iono_utc,d.leap,v);
    expected=d.back_utc;
    expected.ion_alpha=reshape(expected.ion_alpha,1,4);expected.ion_beta=reshape(expected.ion_beta,1,4);
    assert(isequal(b,expected));
    for j=1:numel(d.pages)
        p=d.pages(j);if p.sf==4,want=p4{p.page};else,want=p5{p.page};end
        assert(~isempty(want) && isequal(double(want.payload),reshape(p.payload,1,8)), ...
            'PS production pages differ from independent MATLAB semantics');
        pages=pages+1;
    end
    assert(numel(d.pages)==35 && sum(~cellfun(@isempty,p4))+sum(~cellfun(@isempty,p5))==35);
end
sem=ref.datasets(3).almanac;
assert(sem.count==32 && sem.raw_week==398 && sem.week==2446 && sem.toa==61440);
assert(sem.sv(1).svn==80 && sem.sv(1).config==4 && sem.sv(1).as_flag==1);
assert(abs(sem.sv(1).delta_i-4.16755676269531e-3*pi)<1e-16);
report=struct('datasets',numel(ref.datasets),'pages',pages,'records_readback',records, ...
    'production_source',ref.production_source,'sem_fixture_sha256',ref.sem_fixture_sha256, ...
    'scope','Host C execution and ARM compilation only; not a complete frame or IQ scheduler');
fprintf('PS C navigation: %d pages and %d quantized records match independent MATLAB\n',pages,records);
end
